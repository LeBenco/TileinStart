#pragma once
#include "platform.h"

// What the players of this computer play: music, a video, the sound of a page. They tell Windows
// for its own media controls, and Windows tells any program that asks. Nothing is asked unless
// the settings want it, and only while the menu is open.
namespace tis::players {
// What a click on a tile can ask of its player.
enum class Button : std::uint8_t { None, Toggle, Next };
struct Track {
    // Windows 11 names a player by its application identifier. Windows 10 does it only for a
    // package, and gives the file name of the program for any other: "vlc.exe".
    wstring player;
    wstring title,artist;
    Picture cover; // Nothing when the player gives none.
    bool playing=false; // Paused otherwise.
    bool toggles=false,skips=false; // It can be paused or resumed, and go to the next one.
};
using Tracks=vector<std::shared_ptr<const Track>>;

// All of these are called from the interface thread. Windows is only called from another one,
// which starts the first time that something is asked. It posts the message to the window when
// what is played has changed.
void watch(HWND window,UINT message);
// While the menu is open. Windows 10 does not tell of a player that starts in the meantime: it is
// found within the first second, or else the next time.
void follow();
void rest(bool forget=false); // Nothing is followed any more. What was last read stays, unless it is to be forgotten.
void press(const wstring& player,Button);
Tracks take(); // Once the message has come. Those that play come before those that are paused.
void stop();   // Before the program ends.
}
