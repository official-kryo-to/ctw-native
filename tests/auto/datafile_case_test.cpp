// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The game's file names ("Radio1.mp3") against the APK's lower-case files ("radio1.mp3"): on a file system that tells
// case apart every radio station and cutscene track was missing. The opening half can only fail there; the matching
// half runs the same on every platform. Synthetic files only.
#include "audio/audio.h"
#include "os/datafile.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}

int main() {
    namespace fs = std::filesystem;
    const std::vector<std::string> names = {"radio2.mp3", "radio1.mp3", "RADIO1.mp3", "dfa.mp3"};
    const std::string* m = Data_MatchName(names, "Radio2.mp3");
    check(m && *m == "radio2.mp3", "a name that differs only in case is found");
    m = Data_MatchName(names, "radio1.mp3");
    check(m && *m == "radio1.mp3", "the exact name comes first");
    m = Data_MatchName(names, "Radio1.mp3");
    check(m && *m == "RADIO1.mp3", "of several, always the same one");
    check(!Data_MatchName(names, "Radio3.mp3"), "a missing file stays missing");
    check(!Data_MatchName(names, "Radio.mp3"), "a shorter name is another file");

    const fs::path dir = fs::temp_directory_path() / "ctw_datafile_case_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    {   // twenty silent MPEG 1 layer III frames: 128 kbit/s, 44.1 kHz, stereo, 417 bytes each
        std::string frame(417, '\0');
        frame[0] = (char)0xFF; frame[1] = (char)0xFB; frame[2] = (char)0x90;
        std::ofstream out(dir / "radio1.mp3", std::ios::binary);
        for (int i = 0; i < 20; ++i) out << frame;
    }
    const std::string base = dir.generic_u8string();
    std::vector<uint8_t> bytes;
    check(Data_ReadAll(base + "/Radio1.mp3", bytes) && bytes.size() == 20 * 417, "Radio1.mp3 opens radio1.mp3");
    check(Data_Exists(base + "/RADIO1.MP3"), "and exists");
    check(!Data_Exists(base + "/Radio2.mp3") && !Data_ReadAll(base + "/Radio2.mp3", bytes), "a missing file does not");
    AudioTrackInfo info;   // what decides whether Radio::init offers the station
    check(Audio_Probe(base + "/Radio1.mp3", &info) && info.sampleRate == 44100 && info.seconds > 0.4,
          "the station's track is available");
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
