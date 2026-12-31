#pragma once
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#pragma warning(push)
#pragma warning(disable:4458)
#include <gdiplus.h>
#pragma warning(pop)
#include <memory>
#include <map>
#include <thread>
#include "model.h"

namespace tis {
constexpr UINT toggleMenu=WM_APP+10, sourceReady=WM_APP+11, iconsReady=WM_APP+12,
               hookStatus=WM_APP+14;
void startListening(HWND);
void refreshButton();
void stopListening();
RECT startRect();
struct Snapshot {
    vector<App> catalog, pinned;
    vector<StartGroup> startGroups; // Windows 10, for the initial import only.
    Ids knownUnpinned; // Apps that Windows reports as not pinned.
    wstring error;
    DWORD elapsed=0;
    bool exported=false;
};
struct ProgramCatalog {
    vector<App> apps;
    std::map<wstring,vector<wstring>,Insensitive> folders;
    bool complete=false;
    std::map<wstring,wstring,Insensitive> programs{}; // The program that a classic application starts.
};
using CatalogReady=void(*)(std::shared_ptr<const ProgramCatalog>);
Snapshot refresh(HANDLE cancel,CatalogReady publish=nullptr);
// Read the XML or JSON export as one snapshot. On failure leave it to the Shell.
bool readStartPins(const wstring& text,Snapshot& result);
// The groups an exported Start layout describes, in the order of the document. Folders keep
// their tiles. Unknown applications and tiles this menu cannot show are left out.
vector<StartGroup> parseStartLayout(const wstring& xml,const vector<App>& catalog);
bool launch(const App&);
enum class MenuChoice : std::uint8_t { Cancel, Invoked, PinTile, UnpinTile, EditTile, ClearNotifications };
enum class MenuTarget : std::uint8_t { UnpinnedApp, PinnedApp, Tile };
MenuChoice programMenu(HWND,POINT,const App&,MenuTarget,bool notifications=false); // Some to clear.
bool forwardProgramMenu(UINT,WPARAM,LPARAM,LRESULT&);
using Picture=std::shared_ptr<Gdiplus::Bitmap>;
Picture picture(const Tile&,bool trim=false);
Picture picture(const std::string& file); // The contents of a picture file.
// Where the icon of a shortcut comes from, so the icon picker can open on it.
bool nativeIcon(const App&,wstring& file,int& index);
// True when the shortcut shows another icon than its target's. Gives the target.
bool replacedIcon(const App&,wstring& target);
// The tile background a packaged app declares, once its picture has been loaded.
bool appPlate(const App&,unsigned& color);
// Windows settings and Control Panel tasks, found by name or keyword as the native search
// finds them. Each one is an application with an identifier of its own, which launch() opens.
struct Setting {
    App app;          // "setting:" and its name in the catalogue of Windows. The name is the one shown.
    wstring keywords; // Separated by semicolons, in the language of Windows and in English.
    wstring open;     // Arguments for the Settings application, or a command line.
    bool page=false;  // A page of the Settings application.
    wstring glyph,font; // Its icon: a character of an icon font of Windows.
    wstring icon;     // The icon of a Control Panel task: a file and an index, "file.dll,-12".
};
vector<Setting> parseSettings(const wstring& xml); // Texts resolved, entries that do not apply left out.
void publishSettings(vector<Setting>);
void loadSettings(); // Reads the catalogue of Windows. Takes a moment: off the interface thread.
vector<App> findSettings(const wstring& query); // Best first. Empty until the catalogue is read.
bool isSetting(const App&);
bool openSetting(const App&);
wstring settingCommand(const App&,bool& page); // What openSetting runs.
wstring settingGlyph(const App&,wstring& font);
bool settingIcon(const App&,wstring& file,int& index);
// A command typed in the search box, as the Run dialog of Windows accepts one. findCommand gives
// it as an application with an identifier of its own, or nothing. It never starts anything.
vector<App> findCommand(const wstring& query);
bool isCommand(const App&);
bool opensTerminal(const App&); // A console program or a script, rather than a window.
bool runCommand(const App&);
struct CommandLine {
    wstring file,parameters;
    wstring program;     // The .exe it starts, for its icon. Empty for an address, a folder, a script.
    bool terminal=false;
};
bool commandLine(const App&,CommandLine&); // What runCommand starts.
void trace(const wstring& line);
// The words of a text on one line.
inline wstring oneLine(const wstring& text) {
    wstring line;
    for (const wchar_t c:text) {
        if (!iswspace(c)) line+=c;
        else if (!line.empty() && line.back()!=L' ') line+=L' ';
    }
    if (!line.empty() && line.back()==L' ') line.pop_back();
    return line;
}
}
