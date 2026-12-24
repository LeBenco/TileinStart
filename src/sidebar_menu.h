#pragma once
#include "platform.h"

namespace tis::sidebar {

enum class Command : std::uint8_t {
    cancel, sleep, hibernate, off, restart, updateOff, updateRestart,
    identity, manage, lock, switchUser, signOut
};

struct Options {
    bool sleep=false, hibernate=false;
    bool off=true, restart=true, update=false;
};
vector<Command> commands(Options options);
DWORD shutdownFlags(Command command);
bool canHibernate(const SYSTEM_POWER_CAPABILITIES& capabilities);
int trackPopup(HMENU menu,UINT flags,POINT anchor,HWND owner);
Command trackPower(HWND owner,POINT anchor);
Command trackAccount(HWND owner,POINT anchor);
bool tracking();
void measure(HWND owner,MEASUREITEMSTRUCT* item);
void draw(HWND owner,const DRAWITEMSTRUCT* item);
DWORD execute(Command command);

}
