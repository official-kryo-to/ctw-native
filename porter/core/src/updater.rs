// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//! Self-update metadata parsing, integrity verification, and safe exe swap helpers.

use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::fs::{self, File};
use std::io::Read;
use std::path::{Path, PathBuf};

pub const LATEST_RELEASE_URL: &str = "https://api.github.com/repos/official-kryo-to/ctw-native/releases/latest";
pub const DOWNLOAD_URL_PREFIX: &str = "https://github.com/official-kryo-to/ctw-native/releases/download/";
pub const PORTER_ASSET_NAME: &str = "CTW-Native-Porter.exe";
pub const CHECKSUMS_ASSET_NAME: &str = "SHA256SUMS.txt";

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub struct UpdateInfo {
    pub available: bool,
    pub current_version: String,
    pub latest_version: String,
    pub html_url: String,
    pub download_url: String,
    pub checksums_url: Option<String>,
    pub asset_size: u64,
    pub notes: String,
}

#[derive(Deserialize)]
struct GitHubRelease {
    tag_name: String,
    #[serde(default)]
    draft: bool,
    #[serde(default)]
    prerelease: bool,
    html_url: String,
    #[serde(default)]
    body: Option<String>,
    #[serde(default)]
    assets: Vec<GitHubAsset>,
}

#[derive(Deserialize)]
struct GitHubAsset {
    name: String,
    browser_download_url: String,
    size: u64,
}

/// Parses `MAJOR.MINOR.PATCH` (with optional leading `v`/`V`).
pub fn parse_version(s: &str) -> Option<(u64, u64, u64)> {
    let trimmed = s.trim().trim_start_matches(['v', 'V']);
    let mut parts = trimmed.split('.');
    let major = parts.next()?.parse::<u64>().ok()?;
    let minor = parts.next()?.parse::<u64>().ok()?;
    let patch = parts.next()?.parse::<u64>().ok()?;
    if parts.next().is_some() {
        return None;
    }
    Some((major, minor, patch))
}

pub fn is_newer(current: &str, latest: &str) -> bool {
    match (parse_version(current), parse_version(latest)) {
        (Some(cur), Some(lat)) => lat > cur,
        _ => false,
    }
}

pub fn parse_latest_release(current_version: &str, json: &str) -> Result<UpdateInfo, String> {
    let release: GitHubRelease = serde_json::from_str(json).map_err(|e| format!("Invalid release metadata: {e}"))?;

    if release.draft || release.prerelease {
        return Err("Latest release is a draft or prerelease.".to_string());
    }

    let latest_trimmed = release.tag_name.trim().trim_start_matches(['v', 'V']);
    if parse_version(latest_trimmed).is_none() {
        return Err(format!("Unsupported release version tag: {}", release.tag_name));
    }

    let porter_asset = release
        .assets
        .iter()
        .find(|a| a.name == PORTER_ASSET_NAME)
        .ok_or_else(|| format!("Release {latest_trimmed} is missing {PORTER_ASSET_NAME}."))?;

    if !porter_asset.browser_download_url.starts_with(DOWNLOAD_URL_PREFIX) {
        return Err("Refusing untrusted Porter download URL.".to_string());
    }

    let checksums_url = match release.assets.iter().find(|a| a.name == CHECKSUMS_ASSET_NAME) {
        Some(asset) => {
            if !asset.browser_download_url.starts_with(DOWNLOAD_URL_PREFIX) {
                return Err("Refusing untrusted checksums download URL.".to_string());
            }
            Some(asset.browser_download_url.clone())
        }
        None => None,
    };

    let available = is_newer(current_version, latest_trimmed);

    Ok(UpdateInfo {
        available,
        current_version: current_version.trim().trim_start_matches(['v', 'V']).to_string(),
        latest_version: latest_trimmed.to_string(),
        html_url: release.html_url,
        download_url: porter_asset.browser_download_url.clone(),
        checksums_url,
        asset_size: porter_asset.size,
        notes: release.body.unwrap_or_default(),
    })
}

/// Parses `sha256sum` output lines (`<64-hex>  <name>` or `<64-hex> *<name>`).
pub fn parse_sha256sums(text: &str, asset_name: &str) -> Option<String> {
    for raw_line in text.lines() {
        let line = raw_line.trim();
        if line.is_empty() {
            continue;
        }
        let mut split = line.splitn(2, char::is_whitespace);
        let hash = split.next()?.trim();
        let rest = split.next()?.trim_start().trim_start_matches('*');
        if rest == asset_name && hash.len() == 64 && hash.bytes().all(|b| b.is_ascii_hexdigit()) {
            return Some(hash.to_ascii_lowercase());
        }
    }
    None
}

pub fn validate_downloaded_exe(path: &Path, min_bytes: u64, expected_sha256: Option<&str>) -> Result<String, String> {
    let meta = fs::metadata(path).map_err(|e| format!("Could not inspect downloaded file: {e}"))?;
    if meta.len() < min_bytes {
        return Err(format!(
            "Downloaded file is too small ({} bytes; expected at least {} bytes).",
            meta.len(),
            min_bytes
        ));
    }

    let mut file = File::open(path).map_err(|e| format!("Could not open downloaded file: {e}"))?;
    let mut magic = [0u8; 2];
    file.read_exact(&mut magic).map_err(|e| format!("Could not read downloaded file header: {e}"))?;
    if &magic != b"MZ" {
        return Err("Downloaded file is not a valid Windows executable.".to_string());
    }

    let mut hasher = Sha256::new();
    hasher.update(magic);
    let mut buf = [0u8; 65_536];
    loop {
        let n = file.read(&mut buf).map_err(|e| format!("Could not read downloaded file: {e}"))?;
        if n == 0 {
            break;
        }
        hasher.update(&buf[..n]);
    }
    let digest = format!("{:x}", hasher.finalize());

    if let Some(expected) = expected_sha256 {
        let norm = expected.trim().to_ascii_lowercase();
        if digest != norm {
            return Err(format!("Checksum mismatch for update (expected {norm}, got {digest})."));
        }
    }

    Ok(digest)
}

fn append_suffix(path: &Path, suffix: &str) -> PathBuf {
    let mut os = path.as_os_str().to_os_string();
    os.push(suffix);
    PathBuf::from(os)
}

pub fn backup_path(current_exe: &Path) -> PathBuf {
    append_suffix(current_exe, ".old")
}

pub fn staged_path(current_exe: &Path) -> PathBuf {
    append_suffix(current_exe, ".update")
}

/// Replaces `current_exe` with `staged_exe` while keeping a `.old` backup until the restarted process cleans it up.
pub fn swap_in_update(current_exe: &Path, staged_exe: &Path) -> Result<PathBuf, String> {
    if !staged_exe.is_file() {
        return Err("Staged update file is missing.".to_string());
    }
    let backup = backup_path(current_exe);
    if backup.exists() {
        let _ = fs::remove_file(&backup);
    }

    fs::rename(current_exe, &backup).map_err(|e| format!("Could not move current executable out of the way: {e}"))?;

    if let Err(e) = fs::rename(staged_exe, current_exe) {
        let rollback = fs::rename(&backup, current_exe);
        return match rollback {
            Ok(()) => Err(format!("Could not install updated executable: {e}")),
            Err(rb) => Err(format!("Could not install updated executable ({e}), and rollback also failed ({rb}).")),
        };
    }

    Ok(backup)
}

pub fn cleanup_stale_files(current_exe: &Path) {
    let _ = fs::remove_file(backup_path(current_exe));
    let _ = fs::remove_file(staged_path(current_exe));
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    use tempfile::TempDir;

    fn sample_release(tag: &str, draft: bool, prerelease: bool, url: &str, with_sums: bool) -> String {
        let sums = if with_sums {
            r#",
            {
              "name": "SHA256SUMS.txt",
              "browser_download_url": "https://github.com/official-kryo-to/ctw-native/releases/download/v0.7.0/SHA256SUMS.txt",
              "size": 180
            }"#
        } else {
            ""
        };
        format!(
            r#"{{
              "tag_name": "{tag}",
              "draft": {draft},
              "prerelease": {prerelease},
              "html_url": "https://github.com/official-kryo-to/ctw-native/releases/tag/{tag}",
              "body": "Notes here",
              "assets": [
                {{
                  "name": "CTW-Native-Porter.exe",
                  "browser_download_url": "{url}",
                  "size": 12345678
                }}{sums}
              ]
            }}"#
        )
    }

    #[test]
    fn parse_version_and_compare() {
        assert_eq!(parse_version("0.7.0"), Some((0, 7, 0)));
        assert_eq!(parse_version(" v1.2.3 "), Some((1, 2, 3)));
        assert_eq!(parse_version("V2.0.10"), Some((2, 0, 10)));
        assert_eq!(parse_version("1.2"), None);
        assert_eq!(parse_version("1.2.3.4"), None);
        assert_eq!(parse_version("1.2.x"), None);

        assert!(is_newer("0.6.0", "0.7.0"));
        assert!(is_newer("0.7.0", "v0.7.1"));
        assert!(is_newer("0.7.0", "1.0.0"));
        assert!(!is_newer("0.7.0", "0.7.0"));
        assert!(!is_newer("0.8.0", "0.7.9"));
    }

    #[test]
    fn parse_latest_release_cases() {
        let url = "https://github.com/official-kryo-to/ctw-native/releases/download/v0.7.0/CTW-Native-Porter.exe";
        let ok = parse_latest_release("0.6.0", &sample_release("v0.7.0", false, false, url, true)).unwrap();
        assert!(ok.available);
        assert_eq!(ok.current_version, "0.6.0");
        assert_eq!(ok.latest_version, "0.7.0");
        assert!(ok.checksums_url.is_some());

        let same = parse_latest_release("0.7.0", &sample_release("v0.7.0", false, false, url, false)).unwrap();
        assert!(!same.available);
        assert!(same.checksums_url.is_none());

        let older = parse_latest_release("0.8.0", &sample_release("v0.7.0", false, false, url, false)).unwrap();
        assert!(!older.available);

        assert!(parse_latest_release("0.6.0", &sample_release("v0.7.0", true, false, url, false)).is_err());
        assert!(parse_latest_release("0.6.0", &sample_release("v0.7.0", false, true, url, false)).is_err());
        assert!(parse_latest_release(
            "0.6.0",
            &sample_release("v0.7.0", false, false, "https://evil.example.com/CTW-Native-Porter.exe", false)
        )
        .is_err());

        let missing_asset = r#"{"tag_name":"v0.7.0","draft":false,"prerelease":false,"html_url":"https://github.com/official-kryo-to/ctw-native/releases/tag/v0.7.0","assets":[]}"#;
        assert!(parse_latest_release("0.6.0", missing_asset).is_err());
    }

    #[test]
    fn parse_sha256sums_handles_formats() {
        let text = "\
0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  CTW-Native-Linux-x86_64.tar.gz\n\
ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789 *CTW-Native-Porter.exe\n\
badhash  CTW-Native-Porter.exe\n";
        assert_eq!(
            parse_sha256sums(text, PORTER_ASSET_NAME).as_deref(),
            Some("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789")
        );
        assert_eq!(parse_sha256sums("1234  CTW-Native-Porter.exe\n", PORTER_ASSET_NAME), None);
        assert_eq!(parse_sha256sums("", PORTER_ASSET_NAME), None);
    }

    #[test]
    fn validate_downloaded_exe_checks_magic_size_and_hash() {
        let dir = TempDir::new().unwrap();
        let good = dir.path().join("good.exe");
        let mut f = File::create(&good).unwrap();
        let mut bytes = vec![b'M', b'Z'];
        bytes.resize(1024, 0x42);
        f.write_all(&bytes).unwrap();
        f.flush().unwrap();

        let digest = validate_downloaded_exe(&good, 512, None).unwrap();
        assert_eq!(validate_downloaded_exe(&good, 512, Some(&digest.to_uppercase())).unwrap(), digest);
        assert!(validate_downloaded_exe(&good, 2048, None).is_err());
        assert!(validate_downloaded_exe(&good, 512, Some(&"0".repeat(64))).is_err());

        let bad_magic = dir.path().join("bad.exe");
        let mut pk = vec![b'P', b'K'];
        pk.resize(512, 0x00);
        fs::write(&bad_magic, pk).unwrap();
        assert!(validate_downloaded_exe(&bad_magic, 512, None).is_err());
    }

    #[test]
    fn swap_in_update_swaps_rolls_back_and_cleans_up() {
        let dir = TempDir::new().unwrap();
        let cur = dir.path().join("CTW-Native-Porter.exe");
        let staged = staged_path(&cur);
        fs::write(&cur, b"old-binary").unwrap();
        fs::write(&staged, b"new-binary").unwrap();

        let backup = swap_in_update(&cur, &staged).unwrap();
        assert_eq!(backup, backup_path(&cur));
        assert_eq!(fs::read(&cur).unwrap(), b"new-binary");
        assert_eq!(fs::read(&backup).unwrap(), b"old-binary");
        assert!(!staged.exists());

        cleanup_stale_files(&cur);
        assert!(!backup.exists());

        // Missing staged file must fail cleanly without moving cur away
        assert!(swap_in_update(&cur, &staged).is_err());
        assert_eq!(fs::read(&cur).unwrap(), b"new-binary");
    }
}
