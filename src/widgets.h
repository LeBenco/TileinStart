#pragma once
#include "card.h"
#include <array>
#include <optional>
#include <tuple>

// The widgets of Windows 11, each on a tile of its own. Microsoft does not document how a program
// other than Windows hosts them: a version of Windows may refuse it one day. None is then
// offered and their tiles say nothing of their contents, as happens before Windows 11, without the
// widget service, or when this program is not installed as a package.
namespace tis::widgets {
// The page of the Microsoft Store with the applications that have widgets, by the link that the
// help of Windows gives.
constexpr wchar_t store[]=L"https://go.microsoft.com/fwlink/?linkid=2226240";
// The sizes of a widget, in the units of its card: small, medium and large.
constexpr float width=300;
constexpr std::array<float,3> heights{146,304,462};
// A widget that an application of this computer offers.
struct Offer {
    wstring id,name;
    vector<int> sizes; // Those that it has, as the places of their heights above, from the smallest.
};
// A widget that a tile shows.
struct Choice {
    wstring id;
    int size=0;       // The place of its height above.
    bool light=false; // It stands on a light ground.
    bool operator==(const Choice& other) const {return id==other.id && size==other.size && light==other.light;}
    bool operator<(const Choice& other) const {return std::tie(id,size,light)<std::tie(other.id,other.size,other.light);}
};
// The icon that the application of a widget gives it: a file, and the package that holds it.
struct Logo {
    wstring package;
    fs::path folder;
    wstring file; // In that folder, without the qualifiers that its name can have there.
};
std::optional<Logo> logo(const wstring& id); // Called from any thread.

// All of these are called from the interface thread. Windows is only called from another one,
// which starts the first time that something is asked. It posts the message to the window when
// the cards or the widgets offered have changed.
void watch(HWND window,UINT message);
// While the menu is open: the widgets of its tiles. Those of the former tiles are given back to
// Windows. Their changes are followed until the menu closes.
void show(const std::set<Choice>&);
void rest(); // The menu is closed: nothing is followed any more. The last cards stay.
void take(); // Once the message has come.
std::shared_ptr<const cards::Card> card(const Choice&); // Nothing until it is read.
// Whether the applications offer any, as it was last read. It is read again for the next time.
// The first time, true while Windows is still answering: its service can take a second to start.
bool available();
vector<Offer> offers(); // Waits for the first reading.
vector<int> sizes(const wstring& id); // Those of this widget. All of them until they are read.
int nearest(const vector<int>& sizes,int wanted); // The one of these to use for the one wanted.
void stop(); // Before the program ends.
}
