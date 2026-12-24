#pragma once
#include <filesystem>
#include <string>

namespace tis {
// When the program stops on an error it did not handle, writes crash-<date>-<time>.log in
// the folder: what stopped it, the call stack as module+offset, and the last notes. The
// offsets are resolved with the .map file of the same build. Nothing leaves the computer.
void installCrashLog(const std::filesystem::path& folder);
// Keeps the last lines of activity in memory for that report. Costs no file access.
void note(const std::wstring& line) noexcept;
}
