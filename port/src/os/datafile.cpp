// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "datafile.h"
#include <cstddef>
#include <algorithm>
#include <filesystem>
#ifdef _WIN32
#define SEEK64 _fseeki64
#else
#define SEEK64 fseeko
#endif

namespace fs = std::filesystem;

namespace {
char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c | 0x20) : c; }

FILE* openReal(const std::string& path) {
#ifdef _WIN32
    return _wfopen(fs::u8path(path).wstring().c_str(), L"rb");
#else
    if (FILE* f = std::fopen(path.c_str(), "rb")) return f;
    const std::string found = Data_FindFile(path);
    return found.empty() ? nullptr : std::fopen(found.c_str(), "rb");
#endif
}
}  // namespace

const std::string* Data_MatchName(const std::vector<std::string>& names, const std::string& name) {
    const std::string* found = nullptr;
    for (const std::string& n : names) {
        if (n == name) return &n;
        if (n.size() == name.size() &&
            std::equal(n.begin(), n.end(), name.begin(), [](char a, char b) { return lower(a) == lower(b); }) &&
            (!found || n < *found))
            found = &n;   // (the directory's order is not defined: always the same one of several)
    }
    return found;
}

std::string Data_FindFile(const std::string& path) {
    std::error_code ec;
    const fs::path wanted = fs::u8path(path);
    if (fs::is_regular_file(wanted, ec)) return path;
    std::vector<std::string> names;
    const fs::path dir = wanted.has_parent_path() ? wanted.parent_path() : fs::path(".");
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type;
        if (it->is_regular_file(type)) names.push_back(it->path().filename().u8string());
    }
    const std::string* name = Data_MatchName(names, wanted.filename().u8string());
    return name ? (wanted.parent_path() / fs::u8path(*name)).generic_u8string() : std::string();
}

bool DataFile::open(const std::string& path) {
    close();
    if (!(fp_ = openReal(path))) return false;
    SEEK64(fp_, 0, SEEK_END);
#ifdef _WIN32
    size_ = (uint64_t)_ftelli64(fp_);
#else
    size_ = (uint64_t)ftello(fp_);
#endif
    base_ = 0;
    pos_ = 0;
    SEEK64(fp_, (int64_t)base_, SEEK_SET);
    return true;
}

void DataFile::close() {
    if (fp_) std::fclose(fp_);
    fp_ = nullptr;
    base_ = size_ = pos_ = 0;
}

bool DataFile::seek(uint64_t p) {
    if (!fp_ || p > size_) return false;
    if (SEEK64(fp_, (int64_t)(base_ + p), SEEK_SET) != 0) return false;
    pos_ = p;
    return true;
}

size_t DataFile::read(void* out, size_t bytes) {
    if (!fp_ || pos_ >= size_) return 0;
    bytes = (size_t)std::min<uint64_t>(bytes, size_ - pos_);
    size_t n = std::fread(out, 1, bytes, fp_);
    pos_ += n;
    return n;
}

bool Data_Exists(const std::string& path) {
    return !Data_FindFile(path).empty();
}

bool Data_ReadAll(const std::string& path, std::vector<uint8_t>& out) {
    DataFile f;
    if (!f.open(path)) return false;
    out.resize((size_t)f.size());
    return f.read(out.data(), out.size()) == out.size();
}

std::vector<std::string> Data_List(const std::string& dir) {
    std::vector<std::string> files;
    std::error_code ec;
    const fs::path root = fs::u8path(dir);
    for (auto& e : fs::recursive_directory_iterator(root, ec))
        if (e.is_regular_file(ec)) files.push_back(fs::relative(e.path(), root, ec).generic_u8string());
    return files;
}
