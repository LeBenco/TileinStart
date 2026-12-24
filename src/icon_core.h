// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
// From IconicFolders (core.h): the read-only part needed to load an icon.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <optional>

namespace iconic {
namespace fs = std::filesystem;
struct IconInfo { std::wstring resource; fs::path source; int index = 0; };
struct IconData {
    fs::path source;
    int index = 0;
    bool image = false;
    UINT width = 0, height = 0;
    std::vector<unsigned char> bytes;
};
// Reads the icon of a folder from its desktop.ini. Nothing is written.
class Ini {
public:
    explicit Ini(const std::vector<unsigned char>& bytes);
    std::wstring icon() const;
private:
    enum class Encoding { Ansi, Utf8Bom, Utf16LE, Utf16BE } encoding_;
    std::wstring text_;
    std::wstring decodeValue(const std::wstring&) const;
};
std::vector<unsigned char> readFile(const fs::path&, size_t limit = 16 * 1024 * 1024);
void validateIconBytes(const std::vector<unsigned char>&);
IconInfo inspect(const fs::path& folder);
}
