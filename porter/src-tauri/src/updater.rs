// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//! Windows self-updater backend: checks GitHub Releases over WinHTTP, verifies PE magic and SHA-256,
//! swaps the running exe via rename + rollback, and relaunches with cleanup of `.old`.

use ctw_porter_core::updater::{
    cleanup_stale_files, parse_latest_release, parse_sha256sums, staged_path, swap_in_update, validate_downloaded_exe,
    UpdateInfo, CHECKSUMS_ASSET_NAME, DOWNLOAD_URL_PREFIX, LATEST_RELEASE_URL, PORTER_ASSET_NAME,
};
use serde::Serialize;
use std::fs::{self, File};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::Duration;
use tauri::{AppHandle, Emitter};

const MIN_EXE_BYTES: u64 = 100 * 1024;

#[derive(Serialize, Clone)]
#[serde(rename_all = "camelCase")]
pub struct UpdateProgressEvent {
    pub stage: &'static str,
    pub bytes_done: u64,
    pub bytes_total: u64,
}

/// Waits briefly for the replaced parent process (if `--wait-pid` was passed) and removes `.old` / `.update` files.
pub fn cleanup_on_startup() {
    let mut args = std::env::args_os().skip(1);
    let mut wait_pid: Option<u32> = None;
    let mut updated_from: Option<PathBuf> = None;

    while let Some(arg) = args.next() {
        if arg == "--wait-pid" {
            if let Some(val) = args.next() {
                wait_pid = val.to_string_lossy().parse::<u32>().ok();
            }
        } else if arg == "--updated-from" {
            if let Some(val) = args.next() {
                updated_from = Some(PathBuf::from(val));
            }
        }
    }

    if let Some(pid) = wait_pid {
        wait_for_pid(pid);
    }

    if let Some(old_path) = updated_from {
        for _ in 0..12 {
            match fs::remove_file(&old_path) {
                Ok(()) => break,
                Err(e) if e.kind() == std::io::ErrorKind::NotFound => break,
                Err(_) => std::thread::sleep(Duration::from_millis(150)),
            }
        }
    }

    if let Ok(exe) = std::env::current_exe() {
        cleanup_stale_files(&exe);
    }
}

#[cfg(windows)]
fn wait_for_pid(pid: u32) {
    use windows_sys::Win32::Foundation::CloseHandle;
    use windows_sys::Win32::System::Threading::{OpenProcess, WaitForSingleObject, PROCESS_SYNCHRONIZE};

    unsafe {
        let handle = OpenProcess(PROCESS_SYNCHRONIZE, 0, pid);
        if !handle.is_null() {
            WaitForSingleObject(handle, 10_000);
            CloseHandle(handle);
        }
    }
}

#[cfg(not(windows))]
fn wait_for_pid(_pid: u32) {}

pub fn check_for_update() -> Result<UpdateInfo, String> {
    let body = http_get_text(LATEST_RELEASE_URL)?;
    parse_latest_release(env!("CARGO_PKG_VERSION"), &body)
}

pub fn install_update(app: &AppHandle, info: &UpdateInfo) -> Result<(), String> {
    if !info.download_url.starts_with(DOWNLOAD_URL_PREFIX) {
        return Err("Refusing untrusted download URL.".to_string());
    }
    if let Some(ref sums_url) = info.checksums_url {
        if !sums_url.starts_with(DOWNLOAD_URL_PREFIX) {
            return Err("Refusing untrusted checksums URL.".to_string());
        }
    }

    let current_exe = std::env::current_exe().map_err(|e| format!("Could not locate the running executable: {e}"))?;
    let staged = staged_path(&current_exe);

    // Probe folder writability before downloading megabytes of data.
    match File::create(&staged) {
        Ok(_) => {
            let _ = fs::remove_file(&staged);
        }
        Err(e) if e.kind() == std::io::ErrorKind::PermissionDenied => {
            return Err(
                "This folder is read-only. Move CTW-Native-Porter.exe to a writable folder (like Downloads) or download the update manually."
                    .to_string(),
            );
        }
        Err(e) => {
            return Err(format!("Cannot write update file next to the Porter: {e}"));
        }
    }

    let expected_sha256 = if let Some(ref sums_url) = info.checksums_url {
        let sums_text = http_get_text(sums_url)?;
        let hash = parse_sha256sums(&sums_text, PORTER_ASSET_NAME).ok_or_else(|| {
            format!("{CHECKSUMS_ASSET_NAME} did not contain a SHA-256 entry for {PORTER_ASSET_NAME}.")
        })?;
        Some(hash)
    } else {
        None
    };

    let _ = app.emit(
        "porter://update-progress",
        UpdateProgressEvent { stage: "downloading", bytes_done: 0, bytes_total: info.asset_size },
    );

    let download_res = http_download_file(&info.download_url, &staged, info.asset_size, &mut |done, total| {
        let _ = app.emit(
            "porter://update-progress",
            UpdateProgressEvent { stage: "downloading", bytes_done: done, bytes_total: total },
        );
    });
    if let Err(e) = download_res {
        let _ = fs::remove_file(&staged);
        return Err(e);
    }

    let _ = app.emit(
        "porter://update-progress",
        UpdateProgressEvent { stage: "verifying", bytes_done: info.asset_size, bytes_total: info.asset_size },
    );

    if let Err(e) = validate_downloaded_exe(&staged, MIN_EXE_BYTES, expected_sha256.as_deref()) {
        let _ = fs::remove_file(&staged);
        return Err(e);
    }

    let _ = app.emit(
        "porter://update-progress",
        UpdateProgressEvent { stage: "installing", bytes_done: info.asset_size, bytes_total: info.asset_size },
    );

    let backup = match swap_in_update(&current_exe, &staged) {
        Ok(b) => b,
        Err(e) => {
            let _ = fs::remove_file(&staged);
            return Err(e);
        }
    };

    let exe_dir = current_exe.parent().unwrap_or_else(|| Path::new("."));
    Command::new(&current_exe)
        .arg("--wait-pid")
        .arg(std::process::id().to_string())
        .arg("--updated-from")
        .arg(&backup)
        .current_dir(exe_dir)
        .spawn()
        .map_err(|e| format!("Updated exe was installed, but relaunch failed: {e}"))?;

    app.exit(0);
    Ok(())
}

#[cfg(windows)]
mod winhttp_impl {
    use core::ffi::c_void;
    use std::fs::File;
    use std::io::{BufWriter, Write};
    use std::path::Path;
    use std::time::{Duration, Instant};
    use windows_sys::Win32::Foundation::GetLastError;
    use windows_sys::Win32::Networking::WinHttp::{
        WinHttpCloseHandle, WinHttpConnect, WinHttpOpen, WinHttpOpenRequest, WinHttpQueryDataAvailable,
        WinHttpQueryHeaders, WinHttpReadData, WinHttpReceiveResponse, WinHttpSendRequest, WinHttpSetOption,
        WinHttpSetTimeouts, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_FLAG_SECURE, WINHTTP_OPTION_REDIRECT_POLICY,
        WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_QUERY_FLAG_NUMBER64, WINHTTP_QUERY_STATUS_CODE,
    };

    struct WinHttpHandle(*mut c_void);

    impl Drop for WinHttpHandle {
        fn drop(&mut self) {
            if !self.0.is_null() {
                unsafe {
                    WinHttpCloseHandle(self.0);
                }
            }
        }
    }

    fn to_wide(s: &str) -> Vec<u16> {
        s.encode_utf16().chain(std::iter::once(0)).collect()
    }

    fn last_err(prefix: &str) -> String {
        let code = unsafe { GetLastError() };
        format!("{prefix} (Windows error {code})")
    }

    fn split_https_url(url: &str) -> Result<(String, u16, String), String> {
        let rest =
            url.strip_prefix("https://").ok_or_else(|| "Only HTTPS URLs are allowed for updates.".to_string())?;
        let (authority, path_and_query) = match rest.find('/') {
            Some(idx) => (&rest[..idx], &rest[idx..]),
            None => (rest, "/"),
        };
        if authority.is_empty() {
            return Err("Invalid update URL host.".to_string());
        }
        let (host, port) = if let Some((h, p)) = authority.rsplit_once(':') {
            let parsed = p.parse::<u16>().map_err(|_| "Invalid port in update URL.".to_string())?;
            (h.to_string(), parsed)
        } else {
            (authority.to_string(), 443u16)
        };
        Ok((host, port, path_and_query.to_string()))
    }

    fn open_request(url: &str, accept: &str) -> Result<(WinHttpHandle, WinHttpHandle, WinHttpHandle), String> {
        let (host, port, path) = split_https_url(url)?;
        let agent = to_wide(&format!("CTW-Native-Porter/{}", env!("CARGO_PKG_VERSION")));
        let session = WinHttpHandle(unsafe {
            WinHttpOpen(agent.as_ptr(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, core::ptr::null(), core::ptr::null(), 0)
        });
        if session.0.is_null() {
            return Err(last_err("Could not initialize Windows HTTP client"));
        }

        unsafe {
            WinHttpSetTimeouts(session.0, 15_000, 15_000, 30_000, 60_000);
        }

        let host_w = to_wide(&host);
        let connect = WinHttpHandle(unsafe { WinHttpConnect(session.0, host_w.as_ptr(), port, 0) });
        if connect.0.is_null() {
            return Err(last_err("Could not connect to update server"));
        }

        let verb_w = to_wide("GET");
        let path_w = to_wide(&path);
        let request = WinHttpHandle(unsafe {
            WinHttpOpenRequest(
                connect.0,
                verb_w.as_ptr(),
                path_w.as_ptr(),
                core::ptr::null(),
                core::ptr::null(),
                core::ptr::null(),
                WINHTTP_FLAG_SECURE,
            )
        });
        if request.0.is_null() {
            return Err(last_err("Could not create update HTTP request"));
        }

        let redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        unsafe {
            WinHttpSetOption(
                request.0,
                WINHTTP_OPTION_REDIRECT_POLICY,
                &redirect_policy as *const u32 as *const c_void,
                core::mem::size_of::<u32>() as u32,
            );
        }

        let headers_w = to_wide(&format!("Accept: {accept}\r\n"));
        let hdr_len = (headers_w.len() - 1) as u32;
        let sent = unsafe { WinHttpSendRequest(request.0, headers_w.as_ptr(), hdr_len, core::ptr::null(), 0, 0, 0) };
        if sent == 0 {
            return Err(last_err("Could not contact update server"));
        }

        if unsafe { WinHttpReceiveResponse(request.0, core::ptr::null_mut()) } == 0 {
            return Err(last_err("No response from update server"));
        }

        let mut status: u32 = 0;
        let mut status_len = core::mem::size_of::<u32>() as u32;
        if unsafe {
            WinHttpQueryHeaders(
                request.0,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                core::ptr::null(),
                &mut status as *mut u32 as *mut c_void,
                &mut status_len,
                core::ptr::null_mut(),
            )
        } == 0
        {
            return Err(last_err("Could not read HTTP status code"));
        }
        if status != 200 {
            return Err(format!("Update server returned HTTP {status}."));
        }

        Ok((session, connect, request))
    }

    pub fn http_get_text(url: &str) -> Result<String, String> {
        let (_session, _connect, request) = open_request(url, "application/vnd.github+json")?;
        let mut out = Vec::new();
        let mut avail: u32 = 0;
        let max_bytes = 2 * 1024 * 1024usize;

        loop {
            if unsafe { WinHttpQueryDataAvailable(request.0, &mut avail) } == 0 {
                return Err(last_err("Failed reading update metadata"));
            }
            if avail == 0 {
                break;
            }
            let chunk_len = avail.min(65_536) as usize;
            let mut buf = vec![0u8; chunk_len];
            let mut read: u32 = 0;
            if unsafe { WinHttpReadData(request.0, buf.as_mut_ptr() as *mut c_void, chunk_len as u32, &mut read) } == 0
            {
                return Err(last_err("Failed receiving update metadata"));
            }
            if read == 0 {
                break;
            }
            if out.len() + read as usize > max_bytes {
                return Err("Update metadata response exceeded size limit.".to_string());
            }
            out.extend_from_slice(&buf[..read as usize]);
        }

        String::from_utf8(out).map_err(|e| format!("Invalid UTF-8 in update metadata: {e}"))
    }

    pub fn http_download_file(
        url: &str,
        dest: &Path,
        fallback_total: u64,
        on_progress: &mut dyn FnMut(u64, u64),
    ) -> Result<(), String> {
        let (_session, _connect, request) = open_request(url, "application/octet-stream")?;

        let mut content_length: u64 = 0;
        let mut cl_size = core::mem::size_of::<u64>() as u32;
        let has_cl = unsafe {
            WinHttpQueryHeaders(
                request.0,
                WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                core::ptr::null(),
                &mut content_length as *mut u64 as *mut c_void,
                &mut cl_size,
                core::ptr::null_mut(),
            )
        } != 0;
        let total = if has_cl && content_length > 0 { content_length } else { fallback_total };

        let file = File::create(dest).map_err(|e| format!("Could not create update file: {e}"))?;
        let mut writer = BufWriter::new(file);
        let mut downloaded: u64 = 0;
        let mut last_emit = Instant::now() - Duration::from_secs(1);
        let mut buf = vec![0u8; 65_536];

        loop {
            let mut avail: u32 = 0;
            if unsafe { WinHttpQueryDataAvailable(request.0, &mut avail) } == 0 {
                return Err(last_err("Failed downloading update"));
            }
            if avail == 0 {
                break;
            }
            let to_read = (avail as usize).min(buf.len()) as u32;
            let mut read: u32 = 0;
            if unsafe { WinHttpReadData(request.0, buf.as_mut_ptr() as *mut c_void, to_read, &mut read) } == 0 {
                return Err(last_err("Failed reading update download stream"));
            }
            if read == 0 {
                break;
            }
            writer.write_all(&buf[..read as usize]).map_err(|e| format!("Could not write downloaded update: {e}"))?;
            downloaded += read as u64;

            if last_emit.elapsed() >= Duration::from_millis(80) {
                last_emit = Instant::now();
                on_progress(downloaded, total.max(downloaded));
            }
        }

        writer.flush().map_err(|e| format!("Could not flush downloaded update: {e}"))?;
        let file = writer.into_inner().map_err(|e| format!("Could not finish downloaded update: {e}"))?;
        file.sync_all().map_err(|e| format!("Could not sync downloaded update to disk: {e}"))?;
        on_progress(downloaded, total.max(downloaded));
        Ok(())
    }
}

#[cfg(not(windows))]
mod winhttp_impl {
    use std::path::Path;

    pub fn http_get_text(_url: &str) -> Result<String, String> {
        Err("Self-update is only supported on Windows.".to_string())
    }

    pub fn http_download_file(
        _url: &str,
        _dest: &Path,
        _fallback_total: u64,
        _on_progress: &mut dyn FnMut(u64, u64),
    ) -> Result<(), String> {
        Err("Self-update is only supported on Windows.".to_string())
    }
}

use winhttp_impl::{http_download_file, http_get_text};
