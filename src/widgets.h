#pragma once
#include "card.h"
#include <tuple>

// The widgets of Windows 11, that a tile can show in place of its icon. Microsoft does not
// document how a program other than Windows hosts them: a version of Windows may refuse it one
// day. The tiles then show their icons, as they do before Windows 11, without the widget service,
// or when this program is not installed as a package.
namespace tis::widgets {
// A widget that an application of this computer offers.
struct Offer {
    wstring id,name;
};
// A widget that a tile shows.
struct Choice {
    wstring id;
    int size=0;       // 0 to 2: small, medium or large.
    bool light=false; // The tile has a light ground.
    bool operator==(const Choice& other) const {return id==other.id && size==other.size && light==other.light;}
    bool operator<(const Choice& other) const {return std::tie(id,size,light)<std::tie(other.id,other.size,other.light);}
};

// All of these are called from the interface thread. Windows is only called from another one,
// which starts the first time that something is asked. It posts the message to the window when
// the cards have changed.
void watch(HWND window,UINT message);
// While the menu is open: the widgets of its tiles. Those of the former tiles are given back to
// Windows. Their changes are followed until the menu closes.
void show(const std::set<Choice>&);
void rest(); // The menu is closed: nothing is followed any more. The last cards stay.
void take(); // Once the message has come.
std::shared_ptr<const cards::Card> card(const Choice&); // Nothing until it is read.
// Reads what the applications offer, then posts this message to this window.
void list(HWND window,UINT message);
vector<Offer> offers();
void stop(); // Before the program ends.
}
