#pragma once
#include "platform.h"
#include <cstdint>
#include <optional>

// The notifications of the other applications that are still in the notification centre of
// Windows. Windows gives them when it is asked, and the menu asks when it opens. The event that
// Windows offers for their changes is not used: it crashes the notification service of Windows 11.
namespace tis::notifications {
struct Message {
    std::uint32_t id=0; // For Windows, to remove it.
    long long time=0;
    wstring title,body; // Empty when only their number was asked for.
    bool operator==(const Message& other) const {
        return id==other.id && time==other.time && title==other.title && body==other.body;
    }
};
struct Sender {
    wstring id,name; // Of the application, as Windows gives them.
    wstring program; // The program registered to answer for a classic application, if any. Its file name can do.
    vector<Message> messages;
};
struct Reading {
    vector<Sender> senders;
    unsigned accent=0x0078d4; // The accent colour of Windows.
};
// An application of the Start menu, or of a tile.
struct Entry {
    wstring id,name,program;
};
// The applications that a sender stands for, or a player: see players.h. Its own identifier tells first, then the program
// that answers for it, and only then its name: two applications can have the same.
vector<wstring> owners(const Sender&,const vector<Entry>&);

enum class Access : std::uint8_t { Allowed, Unasked, Blocked };
// All of these are called from the interface thread. The reading is done on another one, which
// posts the message to the window at its end. The same message, with a parameter that is not
// zero, says that Windows has answered a request for access.
void watch(HWND window,UINT message);
Access access();
void request();      // Windows may ask the user.
void openSettings(); // Where Windows lets the user allow the access. Asks again if it was never answered.
// Removes these notifications from the notification centre, then reads the others. Their texts
// are left alone unless they are wanted.
void read(bool texts,vector<std::uint32_t> removed={});
std::optional<Reading> take(); // Once the message has come.
void stop(); // Before the program ends.
}
