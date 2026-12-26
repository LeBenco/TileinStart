#pragma once
#include "platform.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>

// Looks for a newer version on GitHub and, for a program installed as a package, has Windows
// install it. Adapted from FileSpacer.
namespace tis::update {
using Version=std::array<int,3>;
// What the release workflow publishes beside a package, in TileinStart-update.txt: four lines,
// "TSUP", the version, the SHA-256 of the package and its size in bytes. The addresses are not
// in the file: they follow from the version.
struct Release {
    Version version{};
    std::string sha256;
    std::uint64_t size=0;
};
constexpr std::uint64_t largestPackage=64ull*1024*1024;
std::optional<Release> parse(const std::string& file);
wstring text(const Version&);
wstring packageAddress(const Version&);
wstring releaseAddress(const Version&); // The page of the release.
constexpr wchar_t repository[]=L"https://github.com/LeBenco/TileinStart";

// This program: its version and copyright, as its resources give them.
Version current();
wstring copyright();
bool packaged(); // Installed as an MSIX package. Otherwise it is a file its user copied.

enum class Step : std::uint8_t { Idle, Checking, UpToDate, Available, Downloading, Installing };
struct State {
    Step step=Step::Idle;
    Release release{};    // Once available.
    int percent=0;        // While downloading.
    HRESULT error=S_OK;   // Why the last check or installation stopped.
    bool automatic=false; // Found by the weekly check, not asked for.
};
State state();
wstring describe(HRESULT);

// All of these are called from the interface thread. The work is done on another one, which
// posts the message to the window at each change. Without a window nothing ever reaches the
// network: the test profiles give none.
void watch(HWND window,UINT message);
void check();
void checkWhenDue(); // Once a week at most, whatever the result.
bool due(std::uint64_t last,std::uint64_t now); // In the units of FILETIME.
// Downloads the package found, checks it and hands it to Windows, which closes this program,
// installs the package and starts the program again with these arguments.
void install(const wstring& restart);
void cancel(); // Ends a check or a download. Windows ends an installation by itself.
void stop();   // Before the program ends.
}
