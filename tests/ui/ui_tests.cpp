// Regression tests that drive the real menu with the real mouse and keyboard.
//
// Each case starts Tile in Start on a test profile of its own (--lab), asks the menu what it
// shows (scene.tsv: one line for each thing that can be aimed at, in screen pixels), sends input
// as a user would with SendInput, then checks the scene and the layout the menu saved.
// It needs an interactive, unlocked desktop and takes the mouse and the keyboard: run it in a
// test virtual machine with tests\ui\Run-UiTests.ps1.
#include "../../src/platform.h"
#include "../../src/menu.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <roapi.h>
#include <shcore.h>
#include <systemmediatransportcontrolsinterop.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Notifications.h>
#include <algorithm>
#include <atomic>
#include <set>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace tis;
using Microsoft::WRL::ComPtr;

namespace {
fs::path application,results;
wstring pictured; // The case that runs, until a picture of its failure has been taken.
HWND watched=nullptr; // The window of the menu under test: what has become of it is noted with a failure.
wstring current; // The case that runs.
int stopped=0; // Reports the menu wrote during the case because it stopped on an error.
void screenshot(const fs::path& file);
// Text files in UTF-8, whatever the language of the machine.
void append(const fs::path& file,const wstring& text) {
    std::string bytes(text.size()*4,0);
    bytes.resize(static_cast<size_t>(WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),bytes.data(),static_cast<int>(bytes.size()),nullptr,nullptr)));
    std::ofstream(file,std::ios::app).write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
}

void say(const wstring& line) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[32]{};
    swprintf_s(stamp,L"%02u:%02u:%02u.%03u ",now.wHour,now.wMinute,now.wSecond,now.wMilliseconds);
    append(results/L"journal.txt",stamp+line+L"\n");
}
struct Failure : std::exception {
    wstring reason;
    explicit Failure(wstring text) : reason(std::move(text)) {}
};
// The program a process runs, without its folder.
wstring imageName(DWORD owner) {
    wchar_t image[MAX_PATH]{};
    if (const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,owner)) {
        DWORD length=ARRAYSIZE(image);
        if (!QueryFullProcessImageNameW(process,0,image,&length)) image[0]=0;
        CloseHandle(process);
    }
    return fs::path(image).filename().wstring();
}
// Which window is in front, and whether the menu is still shown and answers: a menu hides when
// another window takes its place, whatever the test did.
wstring surroundings() {
    const HWND front=GetForegroundWindow();
    wchar_t type[64]{};
    GetClassNameW(front,type,ARRAYSIZE(type));
    DWORD owner=0;
    GetWindowThreadProcessId(front,&owner);
    wstring text=L"in front: a window \""+wstring(type)+L"\" of "+imageName(owner);
    if (!watched) return text;
    if (!IsWindow(watched)) return text+L"; the menu has no window any more";
    text+=IsWindowVisible(watched)?L"; the menu is shown":L"; the menu is hidden";
    if (IsHungAppWindow(watched)) text+=L" and does not answer";
    return text;
}
[[noreturn]] void fail(const wstring& what) {
    // The screen as it is when the failure is seen: what the case opened is closed afterwards.
    if (!pictured.empty()) {
        screenshot(results/(std::exchange(pictured,{})+L".png"));
        say(L"   "+surroundings());
    }
    throw Failure(what);
}
void expect(bool ok,const wstring& what) {if (!ok) fail(what);}
// Polls until the condition holds, and with "steady" keeps holding for a quarter of a second.
// Never retries an action.
void until(const std::function<bool()>& condition,const wstring& what,ULONGLONG timeout=10000,bool steady=false) {
    const ULONGLONG stable=steady?250:0;
    const auto start=GetTickCount64();
    ULONGLONG since=0;
    for (;;) {
        if (condition()) {
            if (!since) since=GetTickCount64();
            if (GetTickCount64()-since>=stable) return;
        } else since=0;
        if (GetTickCount64()-start>timeout) fail(L"timeout: "+what);
        Sleep(50);
    }
}
POINT centre(const RECT& r) {return {(r.left+r.right)/2,(r.top+r.bottom)/2};}
bool overlap(const RECT& a,const RECT& b) {return a.left<b.right && b.left<a.right && a.top<b.bottom && b.top<a.bottom;}

// ---- Input, as a user gives it -------------------------------------------------------------
namespace input {
void send(INPUT& event) {
    if (SendInput(1,&event,sizeof(event))!=1) fail(L"input refused: is this an interactive, unlocked desktop?");
}
void move(POINT to) {
    const int left=GetSystemMetrics(SM_XVIRTUALSCREEN),top=GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int wide=GetSystemMetrics(SM_CXVIRTUALSCREEN),high=GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT event{};
    event.type=INPUT_MOUSE;
    event.mi.dx=static_cast<LONG>(std::lround((to.x-left)*65535.0/std::max(1,wide-1)));
    event.mi.dy=static_cast<LONG>(std::lround((to.y-top)*65535.0/std::max(1,high-1)));
    event.mi.dwFlags=MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK;
    send(event);
    until([&] {POINT p{};GetCursorPos(&p);return std::abs(p.x-to.x)<=1 && std::abs(p.y-to.y)<=1;},L"the pointer reaches its target",3000);
}
void glide(POINT to,int steps=10) {
    POINT from{};
    GetCursorPos(&from);
    for (int i=1;i<=steps;++i) {
        move({from.x+(to.x-from.x)*i/steps,from.y+(to.y-from.y)*i/steps});
        Sleep(14);
    }
}
void button(DWORD flags) {
    INPUT event{};
    event.type=INPUT_MOUSE;
    event.mi.dwFlags=flags;
    send(event);
}
// A button held by a test is always released, whatever happens in between.
struct Held {
    bool down=false;
    void press() {button(MOUSEEVENTF_LEFTDOWN);down=true;}
    void release() {if (down) {down=false;button(MOUSEEVENTF_LEFTUP);}}
    ~Held() {
        if (!down) return;
        INPUT event{};
        event.type=INPUT_MOUSE;
        event.mi.dwFlags=MOUSEEVENTF_LEFTUP;
        SendInput(1,&event,sizeof(event));
    }
};
void click(POINT at) {glide(at);Sleep(60);Held held;held.press();Sleep(50);held.release();}
void rightClick(POINT at) {glide(at);Sleep(60);button(MOUSEEVENTF_RIGHTDOWN);Sleep(50);button(MOUSEEVENTF_RIGHTUP);}
// Presses on the middle of what is shown in the rectangle and starts to move it.
void lift(const RECT& what,Held& held) {
    const POINT from=centre(what);
    glide(from);
    Sleep(80);
    held.press();
    Sleep(150);
    glide({from.x+8,from.y+8},4);
}
// Takes what is shown in the rectangle by its middle and drops it on the point.
void drag(const RECT& what,POINT to) {
    Held held;
    lift(what,held);
    glide(to,24);
    Sleep(450); // The menu shows where the tile will land before it is dropped.
    held.release();
}
// The same, by way of a point where it is held until the condition holds: the menu scrolls
// under a tile held near one of its edges. "to" is asked for once the menu has scrolled.
void dragVia(const RECT& what,POINT via,const std::function<bool()>& arrived,const wstring& waiting,const std::function<POINT()>& to) {
    Held held;
    lift(what,held);
    glide(via,24);
    until(arrived,waiting,30000);
    glide(to(),24);
    Sleep(450);
    held.release();
}
void wheel(POINT at,int notches) {
    glide(at);
    Sleep(60);
    const int turn=notches*WHEEL_DELTA;
    INPUT event{};
    event.type=INPUT_MOUSE;
    event.mi.dwFlags=MOUSEEVENTF_WHEEL;
    event.mi.mouseData=static_cast<DWORD>(turn);
    send(event);
}
struct Pressed {
    WORD code;
    explicit Pressed(WORD key) : code(key) {
        INPUT event{};
        event.type=INPUT_KEYBOARD;
        event.ki.wVk=code;
        send(event);
        Sleep(40);
    }
    Pressed(const Pressed&)=delete;
    Pressed& operator=(const Pressed&)=delete;
    ~Pressed() {
        INPUT event{};
        event.type=INPUT_KEYBOARD;
        event.ki.wVk=code;
        event.ki.dwFlags=KEYEVENTF_KEYUP;
        SendInput(1,&event,sizeof(event));
    }
};
void key(WORD code,bool extended=false) {
    INPUT event{};
    event.type=INPUT_KEYBOARD;
    event.ki.wVk=code;
    event.ki.dwFlags=extended?KEYEVENTF_EXTENDEDKEY:0;
    send(event);
    Sleep(30);
    event.ki.dwFlags|=KEYEVENTF_KEYUP;
    send(event);
    Sleep(30);
}
void type(const wstring& text) {
    for (const wchar_t c:text) {
        INPUT event{};
        event.type=INPUT_KEYBOARD;
        event.ki.wScan=c;
        event.ki.dwFlags=KEYEVENTF_UNICODE;
        send(event);
        event.ki.dwFlags|=KEYEVENTF_KEYUP;
        send(event);
        Sleep(35);
    }
}
void doubleClick(POINT at) {
    glide(at);
    Sleep(60);
    for (int i=0;i<2;++i) {
        Held held;
        held.press();
        Sleep(40);
        held.release();
        Sleep(70);
    }
}
// A key pressed while Control is held.
void withControl(WORD code) {
    const Pressed control(VK_CONTROL);
    key(code);
}
}

// ---- What the menu says it shows -----------------------------------------------------------
struct Scene {
    struct Tile {int group=0,index=0;RECT r{};int skip=0;bool folder=false;wstring id,title;int notifications=0;wstring message;};
    struct Player {wstring id,title,artist;bool playing=false,cover=false;RECT toggle{},next{};}; // Of a tile of the same identifier.
    struct Group {int index=0;RECT r{};wstring name;};
    struct Side {wstring name;RECT r{};};
    struct Child {int index=0;RECT r{};bool newRow=false;wstring id,title;};
    struct Row {int index=0;RECT r{};bool selected=false;wstring id,name;};
    struct Branch {int index=0;RECT r{};bool selected=false;int kind=0;wstring id,title;}; // kind: 0 a letter, 1 a folder, 2 an application.
    bool visible=false,dragging=false,busy=false,folderOpen=false,searching=false,drawer=false,editing=false,focused=false,focusTile=false;
    RECT menu{},folder{},search{};
    int offset=0,limit=0,sideways=0,reach=0,found=0,focusGroup=-1,focusIndex=-1;
    int readings=0;     // Readings of the pins of Windows that have ended.
    bool reading=false; // One is going on, or asked for.
    wstring folderId,query,text; // text: everything but the scene number, to compare two scenes.
    std::vector<Tile> tiles;
    std::vector<Player> players;
    std::vector<Group> groups;
    std::vector<Side> sides;
    std::vector<Child> children;
    std::vector<Row> rows;
    std::vector<Branch> branches;
    bool buttonKnown=false; // The Start button, where it is found.
    RECT button{};

    const Tile* tile(const wstring& id) const {for (const auto& t:tiles) if (t.id==id) return &t;return nullptr;}
    const Tile& need(const wstring& id) const {if (const auto* t=tile(id)) return *t;fail(L"no tile "+id+L" on screen");}
    const Group& group(const wstring& name) const {for (const auto& g:groups) if (g.name==name) return g;fail(L"no group "+name+L" on screen");}
    const Side& side(const wstring& name) const {for (const auto& s:sides) if (s.name==name) return s;fail(L"no button "+name+L" on screen");}
    const Row* row(const wstring& id) const {for (const auto& r:rows) if (r.id==id) return &r;return nullptr;}
    // The identifiers of a group, in order, each followed by its empty places: "a1+0 a2+1 ".
    wstring order(const wstring& name) const {
        const int index=group(name).index;
        wstring result;
        for (const auto& t:tiles) if (t.group==index) result+=t.id+L"+"+std::to_wstring(t.skip)+L" ";
        return result;
    }
};
wstring readText(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    wstring text(bytes.size(),0);
    text.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8,0,bytes.data(),static_cast<int>(bytes.size()),text.data(),static_cast<int>(text.size()))));
    return text;
}
Scene parse(const wstring& text) {
    Scene scene;
    size_t at=0;
    while (at<text.size()) {
        const size_t end=std::min(text.find(L'\n',at),text.size());
        std::vector<wstring> f;
        for (size_t p=at;p<=end;) {
            const size_t tab=std::min(text.find(L'\t',p),end);
            f.push_back(text.substr(p,tab-p));
            p=tab+1;
        }
        at=end+1;
        const auto n=[&](size_t i) {return i<f.size()?_wtoi(f[i].c_str()):0;};
        const auto s=[&](size_t i) {return i<f.size()?f[i]:wstring{};};
        const auto r=[&](size_t i) {return RECT{n(i),n(i+1),n(i)+n(i+2),n(i+1)+n(i+3)};};
        if (f.empty()) continue;
        if (f[0]==L"menu") {scene.visible=n(2)!=0;scene.menu=r(3);scene.offset=n(7);scene.limit=n(8);scene.dragging=n(9)!=0;scene.busy=n(10)!=0;scene.sideways=n(11);scene.reach=n(12);scene.readings=n(13);scene.reading=n(14)!=0;}
        else if (f[0]==L"button") {scene.buttonKnown=n(1)!=0;scene.button=r(2);}
        else if (f[0]==L"group") scene.groups.push_back({n(1),r(2),s(6)});
        else if (f[0]==L"tile") scene.tiles.push_back({n(1),n(2),r(3),n(7),n(8)!=0,s(9),s(10),n(11),s(12)});
        else if (f[0]==L"player") scene.players.push_back({s(1),s(2),s(3),n(4)!=0,n(5)!=0,r(6),r(10)});
        else if (f[0]==L"side") scene.sides.push_back({s(1),r(2)});
        else if (f[0]==L"folder") {scene.folderOpen=true;scene.folder=r(1);scene.folderId=s(5);}
        else if (f[0]==L"child") scene.children.push_back({n(1),r(2),n(6)!=0,s(7),s(8)});
        else if (f[0]==L"search") {scene.searching=true;scene.search=r(1);scene.found=n(5);scene.query=s(6);}
        else if (f[0]==L"row") scene.rows.push_back({n(1),r(2),n(6)!=0,s(7),s(8)});
        else if (f[0]==L"focus") {scene.focused=true;scene.focusTile=n(1)!=0;scene.focusGroup=n(2);scene.focusIndex=n(3);}
        else if (f[0]==L"drawer") scene.drawer=true;
        else if (f[0]==L"branch") scene.branches.push_back({n(1),r(2),n(6)!=0,n(7),s(8),s(9)});
        else if (f[0]==L"editing") scene.editing=true;
    }
    const size_t first=text.find(L'\t'),second=text.find(L'\t',first+1);
    scene.text=second==wstring::npos?text:text.substr(second);
    return scene;
}

// ---- The menu under test -------------------------------------------------------------------
// A visible or hidden top-level window of that class which belongs to the process.
HWND windowOf(DWORD process,const wchar_t* type,int control=0) {
    for (HWND window=nullptr;(window=FindWindowExW(nullptr,window,type,nullptr))!=nullptr;) {
        DWORD owner=0;
        GetWindowThreadProcessId(window,&owner);
        if (owner==process && (!control || (IsWindowVisible(window) && GetDlgItem(window,control)))) return window;
    }
    return nullptr;
}
fs::path knownFolder(REFKNOWNFOLDERID which) {
    PWSTR path=nullptr;
    if (FAILED(SHGetKnownFolderPath(which,0,nullptr,&path))) fail(L"a folder of the user is not available");
    const fs::path folder=path;
    CoTaskMemFree(path);
    return folder;
}
fs::path profiles() {return knownFolder(FOLDERID_LocalAppData)/L"TileinStart";}
// The program on a test profile. Its handles are the caller's to close.
PROCESS_INFORMATION startProgram(const wstring& lab) {
    wstring command=L"\""+application.wstring()+L"\" --lab="+lab;
    STARTUPINFOW how{};
    how.cb=sizeof(how);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,0,nullptr,application.parent_path().c_str(),&how,&process))
        fail(L"cannot start "+application.wstring()+L", error "+std::to_wstring(GetLastError()));
    return process;
}
struct Menu {
    wstring id;
    fs::path profile;
    wchar_t folder[MAX_PATH+2]{}; // The profile again, as the Shell wants it to delete it.
    PROCESS_INFORMATION process{};
    HWND window=nullptr;
    UINT sceneRequest=RegisterWindowMessageW(L"TileinStart.Lab.Scene");

    // A profile of its own, with the given layout or none, then the program on it.
    explicit Menu(const Layout* fixture) {
        prepare();
        if (fixture) fixture->save(profile/L"layout.json");
        launch();
        try {awaitMenu();}
        catch (...) {discard();throw;}
    }
    // The same with a layout file given as it is. The program is started and not waited for:
    // it may refuse the file.
    explicit Menu(const std::string& layoutFile) {
        prepare();
        std::ofstream(profile/L"layout.json",std::ios::binary).write(layoutFile.data(),static_cast<std::streamsize>(layoutFile.size()));
        launch();
    }
    Menu(const Menu&)=delete;
    Menu& operator=(const Menu&)=delete;
    ~Menu() {discard();}
    void prepare() {
        GUID unique{};
        CoCreateGuid(&unique);
        wchar_t text[40]{};
        swprintf_s(text,L"%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x",unique.Data1,unique.Data2,unique.Data3,unique.Data4[0],unique.Data4[1],
                   unique.Data4[2],unique.Data4[3],unique.Data4[4],unique.Data4[5],unique.Data4[6],unique.Data4[7]);
        id=text;
        profile=profiles()/(L"Lab-"+id);
        expect(!fs::exists(profile),L"the test profile already exists");
        expect(profile.native().size()<MAX_PATH,L"the test profile has too long a path");
        wcscpy_s(folder,MAX_PATH,profile.c_str());
        fs::create_directories(profile);
    }
    void launch() {
        window=nullptr;
        process=startProgram(id);
    }
    void awaitMenu() {
        until([&] {
            window=windowOf(process.dwProcessId,L"TileinStart.Menu");
            expect(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT,L"the menu exited at once");
            return window!=nullptr;
        },L"the menu creates its window",15000);
        watched=window;
        until([&] {return scene().visible;},L"the menu shows itself",15000);
        settle();
    }
    // A menu that stops on an error writes a report in its profile: kept with the results.
    void keepReports() const noexcept {
        try {
            std::error_code ignored;
            for (fs::directory_iterator at(profile,ignored),end;!ignored && at!=end;at.increment(ignored)) {
                const auto name=at->path().filename().native();
                if (name.rfind(L"crash-",0)!=0) continue;
                wstring kept=current;
                kept+=L'-';
                kept+=name;
                fs::copy_file(at->path(),results/kept,fs::copy_options::overwrite_existing,ignored);
                ++stopped;
            }
        } catch (const std::exception&) {
            ++stopped; // What could not be looked at counts as a report: the case fails rather than hide it.
        }
    }
    // Ends the program if it still runs, then removes the profile.
    void discard() noexcept {
        close();
        watched=nullptr;
        keepReports();
        if (!folder[0]) return;
        SHFILEOPSTRUCTW removal{};
        removal.wFunc=FO_DELETE;
        removal.pFrom=folder; // Ends with two zeros: the buffer is one longer than a path.
        removal.fFlags=FOF_NO_UI;
        SHFileOperationW(&removal);
        folder[0]=0;
    }
    Scene scene() const {
        DWORD_PTR number=0;
        if (!SendMessageTimeoutW(window,sceneRequest,0,0,SMTO_ABORTIFHUNG,5000,&number) || !number) fail(L"the menu does not describe its scene");
        return parse(readText(profile/L"scene.tsv"));
    }
    // Waits until nothing moves any more: two identical scenes 250 ms apart, no gesture, no work pending.
    Scene settle() const {
        Scene last;
        wstring before;
        until([&] {
            last=scene();
            const bool same=last.text==before && !last.dragging && !last.busy;
            before=last.text;
            return same;
        },L"the menu settles",15000,true);
        return last;
    }
    // The layout the menu saved. The menu saves by replacing the file: the test opens it so that
    // it can still be replaced, copies it aside before reading it, and reads again when it came
    // at the very instant of a replacement.
    Layout saved() const {
        const fs::path copy=profile/L"read-by-the-test.json";
        Layout layout;
        until([&] {
            const HANDLE file=CreateFileW((profile/L"layout.json").c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
                                          OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (file==INVALID_HANDLE_VALUE) return false;
            std::string bytes;
            char block[65536];
            DWORD got=0;
            bool read=true;
            for (;;) {
                read=ReadFile(file,block,sizeof(block),&got,nullptr)!=FALSE;
                if (!read || !got) break;
                bytes.append(block,got);
            }
            CloseHandle(file);
            if (!read || bytes.empty()) return false;
            std::ofstream(copy,std::ios::binary).write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
            try {layout=Layout::load(copy);}
            catch (const std::exception&) {return false;}
            return true;
        },L"the saved layout can be read",5000);
        return layout;
    }
    void show() const {
        if (!scene().visible) PostMessageW(window,WM_APP+10,0,0);
        until([&] {return scene().visible;},L"the menu shows itself again");
        settle();
    }
    // A point of the empty band at the top of the menu: no tile is under it.
    POINT rest() const {
        const auto s=scene();
        return {(s.menu.left+s.menu.right)/2,s.menu.top+6};
    }
    // Keys go to the window in front: a click on the empty band at the top brings the menu there.
    void front() const {
        show();
        DWORD owner=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&owner);
        if (owner==process.dwProcessId) return;
        input::click(rest());
        until([&] {DWORD now=0;GetWindowThreadProcessId(GetForegroundWindow(),&now);return now==process.dwProcessId;},L"the menu comes to the front");
    }
    // Closes the menu as its user would. Gives its exit code, or -1 when it had to be ended.
    int close() noexcept {
        if (!process.hProcess) return 0;
        if (window && IsWindow(window)) PostMessageW(window,WM_CLOSE,0,0);
        const bool left=WaitForSingleObject(process.hProcess,10000)==WAIT_OBJECT_0;
        DWORD code=0;
        GetExitCodeProcess(process.hProcess,&code);
        // The program was started by this test: it may be ended by it.
        if (!left) TerminateProcess(process.hProcess,99);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        process={};
        return left?static_cast<int>(code):-1;
    }
    void stop() {
        const int code=close();
        if (code<0) fail(L"the menu did not exit when closed");
        if (code) fail(L"the menu exited with code "+std::to_wstring(code));
    }
    // Closed, then started again on the same profile.
    void restart() {
        stop();
        launch();
        awaitMenu();
    }
};

// A dialog of the menu that holds the given control.
HWND dialog(const Menu& menu,int control) {return windowOf(menu.process.dwProcessId,L"#32770",control);}
POINT middle(HWND control) {
    RECT r{};
    GetWindowRect(control,&r);
    return centre(r);
}
std::vector<DWORD> running(const wchar_t* image) {
    std::vector<DWORD> result;
    DWORD session=0;
    ProcessIdToSessionId(GetCurrentProcessId(),&session);
    HANDLE all=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    PROCESSENTRY32W entry{};
    entry.dwSize=sizeof(entry);
    for (BOOL more=Process32FirstW(all,&entry);more;more=Process32NextW(all,&entry)) {
        DWORD theirs=0;
        if (!_wcsicmp(entry.szExeFile,image) && ProcessIdToSessionId(entry.th32ProcessID,&theirs) && theirs==session) result.push_back(entry.th32ProcessID);
    }
    CloseHandle(all);
    return result;
}
// Asks every visible window of a process to close, as its user would.
void closeWindows(DWORD process) {
    for (HWND window=nullptr;(window=FindWindowExW(nullptr,window,nullptr,nullptr))!=nullptr;) {
        DWORD owner=0;
        GetWindowThreadProcessId(window,&owner);
        if (owner==process && IsWindowVisible(window)) PostMessageW(window,WM_CLOSE,0,0);
    }
}
const CLSID pngEncoder{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
void screenshot(const fs::path& file) {
    const int left=GetSystemMetrics(SM_XVIRTUALSCREEN),top=GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int wide=GetSystemMetrics(SM_CXVIRTUALSCREEN),high=GetSystemMetrics(SM_CYVIRTUALSCREEN);
    HDC screen=GetDC(nullptr),memory=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,wide,high);
    const auto old=SelectObject(memory,bitmap);
    BitBlt(memory,0,0,wide,high,screen,left,top,SRCCOPY);
    SelectObject(memory,old);
    {
        Gdiplus::Bitmap picture(bitmap,nullptr);
        picture.Save(file.c_str(),&pngEncoder);
    }
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr,screen);
}

// ---- Layouts written for the tests ---------------------------------------------------------
// Applications that exist nowhere: their tiles show initials and never change with the machine.
// "known" holds the pins of this Windows, so that the menu does not add them as new tiles.
Ids& known() {
    static Ids pins;
    return pins;
}
constexpr wchar_t CharacterMap[]=L"{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\charmap.exe";
constexpr int PickerTabs=200,PickerResolution=205; // Controls of the icon picker, as numbered in src\picker.cpp.
Layout fixture() {
    Layout layout;
    layout.initialized=true;
    layout.previous=known();
    layout.groups.push_back(Group{L"Alpha",{}});
    for (const auto name:{L"A1",L"A2",L"A3",L"A4"}) layout.add(0,App{wstring(L"TisTest.")+name,name,{}});
    layout.groups.push_back(Group{L"Beta",{}});
    for (const auto name:{L"B1",L"B2"}) layout.add(1,App{wstring(L"TisTest.")+name,name,{}});
    return layout;
}
constexpr wchar_t A1[]=L"TisTest.A1",A2[]=L"TisTest.A2",A3[]=L"TisTest.A3",A4[]=L"TisTest.A4",B1[]=L"TisTest.B1",B2[]=L"TisTest.B2";

// No group stands over another.
void disjoint(const Scene& scene) {
    for (const auto& a:scene.groups) for (const auto& b:scene.groups) expect(&a==&b || !overlap(a.r,b.r),L"groups "+a.name+L" and "+b.name+L" overlap");
}
// Adds groups of two tiles: stacked in the first column, or each in a column of its own after it.
void addGroups(Layout& layout,const wchar_t* name,int count,bool spread) {
    for (int g=0;g<count;++g) {
        layout.groups.push_back(Group{name+std::to_wstring(g),{}});
        layout.groups.back().column=spread?1+g:0;
        for (int t=0;t<2;++t)
            layout.add(layout.groups.size()-1,App{wstring(L"TisTest.")+name+std::to_wstring(g)+L"."+std::to_wstring(t),name+std::to_wstring(g*10+t),{}});
    }
}
// A click on the first tab selects it and gives the keyboard to the tab bar.
void firstTab(HWND settings) {
    const HWND tabs=GetDlgItem(settings,STYLE_TABS);
    RECT strip{};
    GetWindowRect(tabs,&strip);
    input::click({strip.left+18,(strip.top+strip.bottom)/2});
    until([&] {return SendMessageW(tabs,TCM_GETCURSEL,0,0)==0;},L"a click on the first tab selects it",8000);
}
// The settings, opened from the side bar, with the keyboard on their first tab.
HWND openSettings(const Menu& menu) {
    menu.show();
    const auto scene=menu.settle();
    input::click(centre(scene.side(L"style").r));
    HWND settings=nullptr;
    until([&] {settings=dialog(menu,STYLE_TABS);return settings!=nullptr;},L"the settings open",10000);
    expect(SendMessageW(GetDlgItem(settings,STYLE_TABS),TCM_GETITEMCOUNT,0,0)==6,L"the settings do not have six tabs");
    firstTab(settings);
    return settings;
}
// An arrow selects the tab after or before. The tab bar must still have the keyboard: a click
// on a control of the page takes it away.
void stepTab(HWND settings,int step) {
    const HWND tabs=GetDlgItem(settings,STYLE_TABS);
    const auto before=SendMessageW(tabs,TCM_GETCURSEL,0,0);
    input::key(step>0?VK_RIGHT:VK_LEFT,true);
    until([&] {return SendMessageW(tabs,TCM_GETCURSEL,0,0)==before+step;},L"an arrow selects the neighbouring tab",8000);
}
void nextTab(HWND settings) {stepTab(settings,1);}
// The tab of that index, wherever the keyboard is.
void selectTab(HWND settings,int index) {
    firstTab(settings);
    for (int i=0;i<index;++i) nextTab(settings);
}
// A click on a box, until it shows the wanted state.
void tick(HWND settings,int box,bool wanted) {
    const HWND control=GetDlgItem(settings,box);
    expect(control && IsWindowVisible(control),L"the box is not on this tab");
    expect((SendMessageW(control,BM_GETCHECK,0,0)==BST_CHECKED)!=wanted,L"the box already shows the wanted state");
    input::click(middle(control));
    until([&] {return (SendMessageW(control,BM_GETCHECK,0,0)==BST_CHECKED)==wanted;},L"a click changes the box",8000);
}
// Clicks on a box of three states, until it shows the wanted one.
void turnTo(HWND box,LRESULT wanted) {
    expect(box && IsWindowVisible(box),L"the box is not shown");
    for (int clicks=0;SendMessageW(box,BM_GETCHECK,0,0)!=wanted;++clicks) {
        expect(clicks<3,L"three clicks never give the box the wanted state");
        const auto before=SendMessageW(box,BM_GETCHECK,0,0);
        input::click(middle(box));
        until([&] {return SendMessageW(box,BM_GETCHECK,0,0)!=before;},L"a click changes the box",8000);
    }
}
// The text of a window of the menu. Asked from the window itself: Windows does not give the
// text of a field of another program otherwise.
wstring textOf(HWND window) {
    DWORD_PTR length=0,copied=0;
    if (!SendMessageTimeoutW(window,WM_GETTEXTLENGTH,0,0,SMTO_ABORTIFHUNG,3000,&length)) return {};
    wstring text(length+1,0);
    if (!SendMessageTimeoutW(window,WM_GETTEXT,text.size(),reinterpret_cast<LPARAM>(text.data()),SMTO_ABORTIFHUNG,3000,&copied)) return {};
    text.resize(copied);
    return text;
}
// Closes a dialog with one of its buttons.
void press(HWND box,int button) {
    input::click(middle(GetDlgItem(box,button)));
    until([&] {return !IsWindow(box);},L"the button closes the dialog",8000);
}
void saveSettings(HWND settings) {press(settings,IDOK);}
// Replaces the text of a field as its user would: a click in it, everything selected, the new text typed.
void replaceText(HWND field,const wstring& text) {
    expect(field && IsWindowVisible(field) && IsWindowEnabled(field),L"the field cannot be typed in");
    input::click(middle(field));
    input::withControl('A');
    input::type(text);
    until([&] {return textOf(field)==text;},L"the field shows "+text,8000);
}
// A click gives the keyboard to a slider; Home then takes it to its start, End to its end.
int slide(HWND slider,WORD key) {
    expect(slider && IsWindowVisible(slider) && IsWindowEnabled(slider),L"the slider cannot be moved");
    input::click(middle(slider));
    input::key(key,true);
    const auto wanted=SendMessageW(slider,key==VK_HOME?TBM_GETRANGEMIN:TBM_GETRANGEMAX,0,0);
    until([&] {return SendMessageW(slider,TBM_GETPOS,0,0)==wanted;},L"the key takes the slider to its end",8000);
    return static_cast<int>(wanted);
}
// The plate of a tile shows the colour (0xRRGGBB). Looked at on the screen, away from the
// picture of the tile: one eighth in from its top left corner. No pointer may be over the tile.
bool colourShows(POINT at,unsigned colour);
bool plateShows(const RECT& tile,unsigned colour) {
    return colourShows({tile.left+(tile.right-tile.left)/8,tile.top+(tile.bottom-tile.top)/8},colour);
}
// The screen shows the colour (0xRRGGBB) at the point.
bool colourShows(POINT at,unsigned colour) {
    HDC screen=GetDC(nullptr);
    const COLORREF pixel=GetPixel(screen,at.x,at.y);
    ReleaseDC(nullptr,screen);
    // A pixel of the screen is 0x00BBGGRR.
    const auto alike=[](unsigned seen,unsigned wanted) {return std::abs(static_cast<int>(seen&255u)-static_cast<int>(wanted&255u))<=6;};
    return pixel!=CLR_INVALID && alike(pixel,colour>>16u) && alike(pixel>>8u,colour>>8u) && alike(pixel>>16u,colour);
}
// A window of that class shown somewhere inside the root.
HWND inside(HWND root,const wchar_t* type) {
    for (HWND child=nullptr;(child=FindWindowExW(root,child,nullptr,nullptr))!=nullptr;) {
        wchar_t name[64]{};
        GetClassNameW(child,name,ARRAYSIZE(name));
        if (!_wcsicmp(name,type) && IsWindowVisible(child)) return child;
        if (const HWND deeper=inside(child,type)) return deeper;
    }
    return nullptr;
}
// The dialogs of the menu that are windows of their own on screen.
int dialogsShown(const Menu& menu) {
    int count=0;
    for (HWND window=nullptr;(window=FindWindowExW(nullptr,window,L"#32770",nullptr))!=nullptr;) {
        DWORD owner=0;
        GetWindowThreadProcessId(window,&owner);
        if (owner==menu.process.dwProcessId && IsWindowVisible(window)) ++count;
    }
    return count;
}
void awaitPopup(ULONGLONG timeout=8000) {
    until([] {const HWND popup=FindWindowW(L"#32768",nullptr);return popup && IsWindowVisible(popup);},L"the menu of the tile opens",timeout);
}
// The editor of a tile, opened from the menu of the tile: "entry" counts its entries from the top.
HWND openEditor(const Menu& menu,const wstring& id,int entry=1) {
    menu.show();
    const auto scene=menu.settle();
    input::rightClick(centre(scene.need(id).r));
    awaitPopup();
    for (int i=0;i<entry;++i) input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    HWND editor=nullptr;
    until([&] {editor=dialog(menu,RESET_TILE);return editor!=nullptr;},L"the editor of the tile opens",10000);
    return editor;
}
Tile savedTile(const Menu& menu,const wstring& id) {
    auto saved=menu.saved();
    const auto* tile=saved.find(id);
    if (!tile) fail(L"no tile "+id+L" in the saved layout");
    return *tile;
}
// Every text of a dialog fits the control that shows it. Measured in the font the dialogs are
// made with, Segoe UI of 10 points. A box needs room for its mark, a button for its border. A
// text goes on to other lines where its control has the height for them.
// Returns how many texts were measured: a dialog where none is found was not looked at.
int textsFit(HWND box,const wstring& where) {
    const int dpi=static_cast<int>(GetDpiForWindow(box));
    const HFONT font=CreateFontW(-MulDiv(10,dpi,72),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
                                 DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const HDC dc=GetDC(nullptr);
    const auto old=SelectObject(dc,font);
    wstring cut;
    int measured=0;
    for (HWND control=nullptr;(control=FindWindowExW(box,control,nullptr,nullptr))!=nullptr;) {
        if (!IsWindowVisible(control)) continue;
        wchar_t type[32]{};
        GetClassNameW(control,type,ARRAYSIZE(type));
        const auto style=static_cast<DWORD>(GetWindowLongPtrW(control,GWL_STYLE));
        int room=0;
        bool wraps=false;
        RECT need{},have{};
        GetClientRect(control,&have);
        if (!_wcsicmp(type,L"SysLink")) {
            ++measured;
            if (SendMessageW(control,LM_GETIDEALHEIGHT,static_cast<WPARAM>(have.right),0)>have.bottom) cut+=L" \""+textOf(control)+L"\" needs more lines;";
            continue;
        }
        if (!_wcsicmp(type,L"Button")) {
            const DWORD kind=style&BS_TYPEMASK;
            if (kind==BS_OWNERDRAW || kind==BS_GROUPBOX) continue;
            room=MulDiv(kind==BS_PUSHBUTTON || kind==BS_DEFPUSHBUTTON?8:18,dpi,96);
        } else if (!_wcsicmp(type,L"Static")) {
            const DWORD kind=style&SS_TYPEMASK;
            if (kind!=SS_LEFT && kind!=SS_CENTER && kind!=SS_RIGHT) continue;
            wraps=true;
        } else continue;
        const auto text=textOf(control);
        if (text.empty()) continue;
        ++measured;
        DrawTextW(dc,text.c_str(),-1,&need,DT_CALCRECT|DT_SINGLELINE);
        if (wraps && need.right>have.right && have.bottom>=2*need.bottom) {
            need={0,0,have.right,0};
            DrawTextW(dc,text.c_str(),-1,&need,DT_CALCRECT|DT_WORDBREAK);
            if (need.bottom>have.bottom) cut+=L" \""+text+L"\" needs more lines;";
        }
        if (need.right+room>have.right)
            cut+=L" \""+text+L"\" needs "+std::to_wstring(need.right+room)+L" pixels and has "+std::to_wstring(have.right)+L";";
    }
    SelectObject(dc,old);
    ReleaseDC(nullptr,dc);
    DeleteObject(font);
    expect(cut.empty(),where+L":"+cut);
    expect(measured>0,where+L": no text was found to measure");
    return measured;
}
// A program the menu started: seen running, the menu hidden behind it, then closed as its user would.
// Started by this test: closed by it.
void startedThenClosed(const Menu& menu,const wchar_t* image,const wstring& name) {
    std::vector<DWORD> started;
    until([&] {started=running(image);return !started.empty();},name+L" starts",15000);
    until([&] {return !menu.scene().visible;},L"the menu hides after a launch",8000);
    until([&] {
        for (const DWORD process:started) closeWindows(process);
        return running(image).empty();
    },name+L" closes",15000);
}
void eraseSearch(const Menu& menu,size_t letters) {
    for (size_t i=0;i<letters;++i) input::key(VK_BACK);
    until([&] {return !menu.scene().searching;},L"erasing the text closes the search",8000);
}
// A file of the user that the program under test writes to: put back as it was when the test ends.
struct KeptFile {
    fs::path file;
    bool existed=false;
    std::uintmax_t size=0;
    explicit KeptFile(fs::path path) : file(std::move(path)) {
        std::error_code ignored;
        existed=fs::exists(file,ignored);
        if (existed) size=fs::file_size(file,ignored);
    }
    KeptFile(const KeptFile&)=delete;
    KeptFile& operator=(const KeptFile&)=delete;
    ~KeptFile() {
        std::error_code ignored;
        if (!existed) fs::remove(file,ignored);
        else if (fs::file_size(file,ignored)>size) fs::resize_file(file,size,ignored);
    }
};
// What the icon picker remembers from one use to the next is in the registry of the user, outside
// the test profile: put aside for the test, then put back.
struct PickerMemory {
    static constexpr wchar_t parent[]=L"Software\\TileinStart",name[]=L"IconPicker",aside[]=L"IconPicker.before-test";
    bool hadParent=false,had=false;
    PickerMemory() {
        HKEY key=nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER,parent,0,KEY_ALL_ACCESS,&key)!=ERROR_SUCCESS) return;
        hadParent=true;
        const auto moved=RegRenameKey(key,name,aside);
        RegCloseKey(key);
        had=moved==ERROR_SUCCESS;
        if (!had && moved!=ERROR_FILE_NOT_FOUND) fail(L"what the icon picker remembers cannot be put aside, error "+std::to_wstring(moved));
    }
    PickerMemory(const PickerMemory&)=delete;
    PickerMemory& operator=(const PickerMemory&)=delete;
    ~PickerMemory() {
        if (!hadParent) {RegDeleteTreeW(HKEY_CURRENT_USER,parent);return;}
        HKEY key=nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER,parent,0,KEY_ALL_ACCESS,&key)!=ERROR_SUCCESS) return;
        RegDeleteTreeW(key,name);
        if (had) RegRenameKey(key,aside,name);
        RegCloseKey(key);
    }
};
// An application that sends notifications, known to Windows by its identifier only, as one that
// is not a package registers it. They go to the notification centre without showing on the
// screen. What it sent and its registration are removed with it.
struct Announcer {
    using Centre=winrt::Windows::UI::Notifications::ToastNotificationManager;
    wstring id,key;
    explicit Announcer(const wchar_t* sender) : id(sender),key(L"Software\\Classes\\AppUserModelId\\"+id) {
        const wchar_t name[]=L"Tile in Start test";
        expect(RegSetKeyValueW(HKEY_CURRENT_USER,key.c_str(),L"DisplayName",REG_SZ,name,sizeof(name))==ERROR_SUCCESS,L"the sender of the notifications cannot be registered");
    }
    Announcer(const Announcer&)=delete;
    Announcer& operator=(const Announcer&)=delete;
    ~Announcer() {
        try {Centre::History().Clear(id);}
        catch (...) {say(L"   the notifications of "+id+L" were not removed");}
        RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER,(L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\"+id).c_str());
    }
    // How many the notification centre holds.
    unsigned left() const {return Centre::History().GetHistory(id).Size();}
    void send(const wstring& title,const wstring& body) const {
        const auto before=left();
        winrt::Windows::Data::Xml::Dom::XmlDocument text;
        text.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text>"+title+L"</text><text>"+body+L"</text></binding></visual></toast>");
        winrt::Windows::UI::Notifications::ToastNotification toast(text);
        toast.SuppressPopup(true);
        Centre::CreateToastNotifier(id).Show(toast);
        until([&] {return left()==before+1;},L"the notification reaches the notification centre",8000);
    }
};
// An application of the Start menu whose identifier is that of a tile. Starting it does nothing:
// it is this program. Removed with it.
struct StartMenuShortcut {
    fs::path file;
    explicit StartMenuShortcut(const wchar_t* id) {
        PWSTR folder=nullptr;
        expect(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs,0,nullptr,&folder)),L"no Start menu folder");
        file=fs::path(folder)/L"Tile in Start test player.lnk";
        CoTaskMemFree(folder);
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr,self,ARRAYSIZE(self));
        ComPtr<IShellLinkW> link;
        ComPtr<IPropertyStore> store;
        ComPtr<IPersistFile> saved;
        PROPVARIANT value{};
        expect(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))) && SUCCEEDED(link->SetPath(self)) &&
               SUCCEEDED(link->SetArguments(L"--idle")) && SUCCEEDED(link.As(&store)) && SUCCEEDED(InitPropVariantFromString(id,&value)),L"the shortcut cannot be made");
        const bool named=SUCCEEDED(store->SetValue(PKEY_AppUserModel_ID,value)) && SUCCEEDED(store->Commit());
        PropVariantClear(&value);
        expect(named && SUCCEEDED(link.As(&saved)) && SUCCEEDED(saved->Save(file.c_str(),TRUE)),L"the shortcut cannot be saved");
        const auto listed=L"shell:AppsFolder\\"+wstring(id);
        until([&] {ComPtr<IShellItem> item;return SUCCEEDED(SHCreateItemFromParsingName(listed.c_str(),nullptr,IID_PPV_ARGS(&item)));},L"the Start menu lists the application of the test",30000);
    }
    StartMenuShortcut(const StartMenuShortcut&)=delete;
    StartMenuShortcut& operator=(const StartMenuShortcut&)=delete;
    ~StartMenuShortcut() {std::error_code ignored;fs::remove(file,ignored);}
};
// This program as a player: Windows learns what it plays through its media controls, as for any
// other. Asked for the next track, it goes to "Second".
class Player {
public:
    std::atomic<bool> playing{true};
    explicit Player(const fs::path& cover) : thread([this,cover] {run(cover);}) {
        until([this] {return state!=0;},L"the player starts",10000);
        if (state<0) {thread.join();fail(L"Windows refuses the player of the test");}
    }
    Player(const Player&)=delete;
    Player& operator=(const Player&)=delete;
    ~Player() {
        PostThreadMessageW(GetThreadId(thread.native_handle()),WM_QUIT,0,0);
        thread.join();
    }
private:
    using Controls=winrt::Windows::Media::SystemMediaTransportControls;
    using Button=winrt::Windows::Media::SystemMediaTransportControlsButton;
    using Status=winrt::Windows::Media::MediaPlaybackStatus;
    void run(const fs::path& cover) {
        const auto apartment=RoInitialize(RO_INIT_MULTITHREADED);
        const HWND owner=CreateWindowExW(0,L"STATIC",L"Player of the test",WS_POPUP,0,0,0,0,nullptr,nullptr,nullptr,nullptr);
        try {
            Controls controls{nullptr};
            winrt::check_hresult(winrt::get_activation_factory<Controls,ISystemMediaTransportControlsInterop>()->GetForWindow(owner,winrt::guid_of<Controls>(),winrt::put_abi(controls)));
            controls.IsEnabled(true);
            controls.IsPlayEnabled(true);
            controls.IsPauseEnabled(true);
            controls.IsNextEnabled(true);
            const auto display=controls.DisplayUpdater();
            const auto show=[display](const wchar_t* title) {
                display.MusicProperties().Title(title);
                display.MusicProperties().Artist(L"Singer");
                display.Update();
            };
            const auto pressed=controls.ButtonPressed(winrt::auto_revoke,[this,show](const Controls& own,const auto& asked) {
                if (asked.Button()==Button::Next) show(L"Second");
                else if (asked.Button()==Button::Play || asked.Button()==Button::Pause) {
                    playing=asked.Button()==Button::Play;
                    own.PlaybackStatus(playing?Status::Playing:Status::Paused);
                }
            });
            winrt::Windows::Storage::Streams::IRandomAccessStream picture{nullptr};
            winrt::check_hresult(CreateRandomAccessStreamOnFile(cover.c_str(),static_cast<DWORD>(winrt::Windows::Storage::FileAccessMode::Read),winrt::guid_of<winrt::Windows::Storage::Streams::IRandomAccessStream>(),winrt::put_abi(picture)));
            display.Type(winrt::Windows::Media::MediaPlaybackType::Music);
            display.Thumbnail(winrt::Windows::Storage::Streams::RandomAccessStreamReference::CreateFromStream(picture));
            show(L"First");
            controls.PlaybackStatus(Status::Playing);
            state=1;
            for (MSG message;GetMessageW(&message,nullptr,0,0)>0;) DispatchMessageW(&message);
            controls.IsEnabled(false);
        } catch (...) {state=-1;}
        DestroyWindow(owner);
        if (SUCCEEDED(apartment)) RoUninitialize();
    }
    std::atomic<int> state{0}; // 1 when it plays, -1 when it could not.
    std::thread thread;
};
// Files made for a test, in a folder of their own: two pictures of different sizes and a note.
struct TestFolder {
    fs::path folder,first,second,note;
    TestFolder() : folder(fs::temp_directory_path()/(L"TisUiTests-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()))),
                 first(folder/L"current.png"),second(folder/L"other.png"),note(folder/(L"note-"+std::to_wstring(GetTickCount64())+L".txt")) {
        fs::create_directories(folder);
        std::ofstream(note) << "Written by a test of Tile in Start.\n";
        paint(first,32,Gdiplus::Color(255,224,48,48));
        paint(second,64,Gdiplus::Color(255,48,96,224));
    }
    TestFolder(const TestFolder&)=delete;
    TestFolder& operator=(const TestFolder&)=delete;
    // What the test made, and nothing else.
    ~TestFolder() {
        std::error_code ignored;
        fs::remove(first,ignored);
        fs::remove(second,ignored);
        fs::remove(note,ignored);
        fs::remove(folder,ignored);
    }
    // A picture of two colours, each on its half.
    struct Halves {Gdiplus::Color left,right;};
    static void halves(const fs::path& file,int wide,int high,const Halves& colours) {
        Gdiplus::Bitmap picture(wide,high,PixelFormat32bppARGB);
        {
            Gdiplus::Graphics canvas(&picture);
            canvas.Clear(colours.left);
            Gdiplus::SolidBrush brush(colours.right);
            canvas.FillRectangle(&brush,wide/2,0,wide-wide/2,high);
        }
        if (picture.Save(file.c_str(),&pngEncoder)!=Gdiplus::Ok) fail(L"cannot write "+file.wstring());
    }
    static void paint(const fs::path& file,int side,Gdiplus::Color colour) {
        Gdiplus::Bitmap picture(side,side,PixelFormat32bppARGB);
        {
            Gdiplus::Graphics canvas(&picture);
            canvas.Clear(colour);
        }
        if (picture.Save(file.c_str(),&pngEncoder)!=Gdiplus::Ok) fail(L"cannot write "+file.wstring());
    }
};
// ---- Cases ---------------------------------------------------------------------------------
// The first start on an empty profile fills the menu from Windows and saves it.
void firstLaunch() {
    Menu menu(nullptr);
    until([&] {return fs::exists(menu.profile/L"layout.json");},L"the first layout is saved",30000);
    const auto scene=menu.settle();
    const auto layout=menu.saved();
    expect(layout.initialized,L"the saved layout is not marked as initialised");
    size_t tiles=0;
    for (const auto& group:layout.groups) tiles+=group.tiles.size();
    expect(scene.tiles.size()==tiles,L"the menu shows "+std::to_wstring(scene.tiles.size())+L" tiles and saved "+std::to_wstring(tiles));
    known()=layout.previous;
    for (const auto& group:layout.groups) for (const auto& tile:group.tiles) {
        known().insert(tile.app.id);
        for (const auto& child:tile.children) known().insert(child.app.id);
    }
    say(L"   Windows gave "+std::to_wstring(tiles)+L" tiles in "+std::to_wstring(layout.groups.size())+L" groups");
}
// A prepared layout is shown as saved: groups, order, every tile inside the menu, no group over another.
void fixtureShown() {
    const auto layout=fixture();
    Menu menu(&layout);
    const auto scene=menu.settle();
    expect(scene.groups.size()==2,L"expected 2 groups, the menu shows "+std::to_wstring(scene.groups.size()));
    expect(scene.order(L"Alpha")==L"TisTest.A1+0 TisTest.A2+0 TisTest.A3+0 TisTest.A4+0 ",L"group Alpha shows "+scene.order(L"Alpha"));
    expect(scene.order(L"Beta")==L"TisTest.B1+0 TisTest.B2+0 ",L"group Beta shows "+scene.order(L"Beta"));
    for (const auto& tile:scene.tiles) {
        expect(tile.r.left>=scene.menu.left && tile.r.right<=scene.menu.right && tile.r.top>=scene.menu.top,L"tile "+tile.id+L" is outside the menu");
        for (const auto& other:scene.tiles) expect(&tile==&other || !overlap(tile.r,other.r),L"tiles "+tile.id+L" and "+other.id+L" overlap");
    }
    expect(scene.need(A1).title==L"A1" && !scene.need(A1).folder,L"tile A1 lost its title");
}
// A tile dropped on the title of its group goes to the end of the group.
void reorderInGroup() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::drag(scene.need(A1).r,centre(scene.group(L"Alpha").r));
    until([&] {return menu.settle().order(L"Alpha")==L"TisTest.A2+0 TisTest.A3+0 TisTest.A4+0 TisTest.A1+0 ";},L"A1 moves to the end of Alpha",8000);
    const auto saved=menu.saved();
    expect(saved.groups[0].tiles.size()==4 && saved.groups[0].tiles[3].app.id==A1,L"the new order was not saved");
}
// A tile dropped on the title of another group joins that group.
void moveToGroup() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::drag(scene.need(A2).r,centre(scene.group(L"Beta").r));
    until([&] {const auto now=menu.settle();return now.order(L"Beta")==L"TisTest.B1+0 TisTest.B2+0 TisTest.A2+0 " && now.order(L"Alpha")==L"TisTest.A1+0 TisTest.A3+0 TisTest.A4+0 ";},
          L"A2 joins Beta",8000);
    const auto saved=menu.saved();
    expect(saved.groups.size()==2 && saved.groups[1].tiles.size()==3 && saved.groups[1].tiles[2].app.id==A2,L"the move was not saved");
}
// A tile dropped on an empty place stays there: nothing else moves and its old place stays empty.
void emptyPlace() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    const RECT a1=scene.need(A1).r,a2=scene.need(A2).r,a4=scene.need(A4).r;
    const int step=a2.left-a1.left;
    expect(step>0 && a4.top>a1.top && a4.left==a1.left,L"Alpha is not laid out three tiles to a row");
    const POINT free{a4.left+2*step+(a4.right-a4.left)/2,(a4.top+a4.bottom)/2};
    input::drag(a1,free);
    until([&] {return menu.settle().order(L"Alpha")==L"TisTest.A2+1 TisTest.A3+0 TisTest.A4+0 TisTest.A1+1 ";},L"A1 lands on the empty place",8000);
    scene=menu.settle();
    expect(scene.need(A1).r.left==a4.left+2*step && scene.need(A1).r.top==a4.top,L"A1 is not on the place it was dropped on");
    expect(scene.need(A2).r.left==a2.left && scene.need(A2).r.top==a2.top && scene.need(A4).r.left==a4.left,L"another tile moved");
    const auto saved=menu.saved();
    expect(saved.groups[0].tiles[0].app.id==A2 && saved.groups[0].tiles[0].skip==1 && saved.groups[0].tiles[3].app.id==A1 && saved.groups[0].tiles[3].skip==1,L"the empty places were not saved");
}
// A tile dropped on the middle of another makes a folder; a click opens it; its menu takes the tiles out again.
void folder() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::drag(scene.need(B2).r,centre(scene.need(B1).r));
    until([&] {const auto now=menu.settle();int in=0;for (const auto& t:now.tiles) if (t.group==now.group(L"Beta").index) ++in;return in==1 && now.tiles.size()==5;},L"B1 and B2 become one folder",8000);
    scene=menu.settle();
    const auto* made=&scene.tiles.back();
    for (const auto& t:scene.tiles) if (t.folder) made=&t;
    expect(made->folder,L"the tile made by the drop is not a folder");
    auto saved=menu.saved();
    expect(saved.groups[1].tiles.size()==1 && saved.groups[1].tiles[0].children.size()==2 && saved.groups[1].tiles[0].children[0].app.id==B1 &&
           saved.groups[1].tiles[0].children[1].app.id==B2,L"the folder was not saved with B1 then B2");
    const wstring folderId=made->id;
    input::click(centre(made->r));
    until([&] {const auto now=menu.scene();return now.folderOpen && now.children.size()==2;},L"the folder opens on its two tiles",8000);
    scene=menu.settle();
    expect(scene.folderId==folderId && scene.children[0].id==B1 && scene.children[1].id==B2,L"the open folder does not show B1 then B2");
    for (const auto& child:scene.children) expect(child.r.left>=scene.folder.left && child.r.right<=scene.folder.right,L"a tile is outside the folder card");
    input::key(VK_ESCAPE);
    until([&] {return !menu.scene().folderOpen;},L"Escape closes the folder",8000);
    menu.show();
    scene=menu.settle();
    // The folder has a menu of its own. Its last entry takes every tile out.
    input::rightClick(centre(scene.need(folderId).r));
    awaitPopup();
    input::key(VK_UP,true); // From no entry, the up arrow goes to the last one.
    input::key(VK_RETURN);
    until([&] {return menu.settle().order(L"Beta")==L"TisTest.B1+0 TisTest.B2+0 ";},L"the tiles leave the folder",8000);
    saved=menu.saved();
    expect(saved.groups[1].tiles.size()==2 && !saved.groups[1].tiles[0].folder(),L"taking the tiles out was not saved");
}
// The arrows move the focus through the side bar, the titles and the tiles. Delete removes the tile under it.
void removeTile() {
    const auto layout=fixture();
    Menu menu(&layout);
    menu.front();
    input::key(VK_RIGHT,true);
    until([&] {return menu.scene().focused;},L"an arrow key gives the focus",8000);
    for (int presses=0;!menu.scene().focusTile;++presses) {
        expect(presses<12,L"the arrows never reach a tile");
        const auto before=menu.scene().text;
        input::key(VK_RIGHT,true);
        until([&] {return menu.scene().text!=before;},L"an arrow key moves the focus",8000);
    }
    auto scene=menu.settle();
    wstring target;
    for (const auto& t:scene.tiles) if (t.group==scene.focusGroup && t.index==scene.focusIndex) target=t.id;
    expect(!target.empty(),L"the focused tile is not on screen");
    input::key(VK_DELETE,true);
    until([&] {return !menu.settle().tile(target);},L"Delete removes the focused tile",8000);
    size_t left=0;
    for (const auto& group:menu.saved().groups) left+=group.tiles.size();
    expect(left==5,L"the removal was not saved");
}
// Typing searches. A program of Windows is offered as a command that opens a terminal, an address
// and a path of the network as commands, and a setting of Windows by its name.
void search() {
    const auto layout=fixture();
    Menu menu(&layout);
    menu.front();
    input::type(L"cmd");
    until([&] {const auto now=menu.scene();return now.searching && now.query==L"cmd" && now.row(L"terminal:cmd");},L"the search offers cmd as a terminal command",10000);
    eraseSearch(menu,3);
    menu.front();
    input::type(L"ms-settings:");
    until([&] {const auto now=menu.scene();return now.searching && now.found==1 && now.rows.size()==1 && now.rows[0].id==L"command:ms-settings:" && now.rows[0].selected;},
          L"the search offers ms-settings: alone and selected",10000);
    eraseSearch(menu,12);
    // A server that does not exist: the path is offered as typed, nothing looks for it.
    menu.front();
    const wstring share=L"\\\\zzqx-server\\share";
    input::type(share);
    until([&] {const auto now=menu.scene();return now.searching && now.query==share && now.row(L"command:"+share);},L"the search offers a path of the network as a command",10000);
    eraseSearch(menu,share.size());
    menu.front();
    const wstring page=L"windows update";
    input::type(page);
    until([&] {
        const auto now=menu.scene();
        return now.searching && std::any_of(now.rows.begin(),now.rows.end(),[](const Scene::Row& row) {return row.id.rfind(L"setting:",0)==0;});
    },L"the search offers a setting of Windows",20000);
    eraseSearch(menu,page.size());
    expect(menu.scene().tiles.size()==6,L"the tiles did not come back after the search");
}
// A click on a tile starts its application and hides the menu.
void launchApplication() {
    expect(running(L"charmap.exe").empty(),L"Character Map is already running: it is left alone");
    auto layout=fixture();
    layout.add(1,App{CharacterMap,L"Character Map",{}});
    Menu menu(&layout);
    const auto scene=menu.settle();
    input::click(centre(scene.need(CharacterMap).r));
    startedThenClosed(menu,L"charmap.exe",L"Character Map");
}
// The settings have six tabs, each with its own controls, and save a box ticked on the third
// one and on the last. A test profile never looks for a new version. It has no widgets either, as
// it is not installed: the tab of the live tiles says so.
void settingsTabs() {
    const auto layout=fixture();
    Menu menu(&layout);
    const HWND settings=openSettings(menu);
    const HWND language=GetDlgItem(settings,LANGUAGE_CTL),columns=GetDlgItem(settings,COLUMNS_CTL),plate=GetDlgItem(settings,PLATE_STYLE),tint=GetDlgItem(settings,TINT_HEX),playing=GetDlgItem(settings,PLAYING_STYLE);
    const auto shown=[&] {return (IsWindowVisible(language)?1:0)+(IsWindowVisible(columns)?2:0)+(IsWindowVisible(plate)?4:0)+(IsWindowVisible(tint)?8:0)+(IsWindowVisible(playing)?16:0);};
    expect(shown()==1,L"the first tab does not show the general settings alone");
    nextTab(settings);
    until([&] {return shown()==2;},L"the second tab shows the layout settings alone",8000);
    expect(IsWindowVisible(GetDlgItem(settings,SCROLL_VERTICAL)) && IsWindowVisible(GetDlgItem(settings,SCROLL_HORIZONTAL)),L"the scrolling boxes are not on the layout tab");
    nextTab(settings);
    until([&] {return shown()==4;},L"the third tab shows the settings of the tiles alone",8000);
    nextTab(settings);
    until([&] {return shown()==16 && IsWindowVisible(GetDlgItem(settings,NOTIFICATIONS_CTL));},L"the fourth tab shows what tiles can show of their applications alone",8000);
    const HWND widgets=GetDlgItem(settings,WIDGETS_NOTE);
    expect(IsWindowVisible(widgets) && textOf(widgets).find(L'\n')!=wstring::npos,L"the settings do not say why there is no widget");
    nextTab(settings);
    until([&] {return shown()==8;},L"the fifth tab shows the background settings alone",8000);
    nextTab(settings);
    until([&] {return shown()==0 && IsWindowVisible(GetDlgItem(settings,LOGO)) && IsWindowVisible(GetDlgItem(settings,SOURCE_LINK));},L"the last tab shows what the program is",8000);
    expect(textOf(GetDlgItem(settings,ABOUT_COPYRIGHT)).find(L"Benco")!=wstring::npos && textOf(GetDlgItem(settings,ABOUT_COPYRIGHT)).find(L'.')!=wstring::npos && IsWindowVisible(GetDlgItem(settings,ABOUT_TILES)),L"the version or the copyright is missing");
    expect(textOf(GetDlgItem(settings,UPDATE_STATUS)).empty() && IsWindowEnabled(GetDlgItem(settings,UPDATE_ACTION)),L"a test profile looked for a new version");
    tick(settings,UPDATE_WEEKLY,true);
    selectTab(settings,2);
    until([&] {return shown()==4;},L"the third tab shows the settings of the tiles again",8000);
    tick(settings,PLATE_STYLE,true);
    saveSettings(settings);
    until([&] {const auto style=menu.saved().style;return style.replacePlate && style.updates;},L"the settings of both tabs are saved",8000);
}
// Groups past the right edge: the wheel scrolls sideways with Shift, down without. Each way can be
// switched off in the settings, and the groups are then laid out to fit.
void scrolling() {
    Layout layout;
    layout.initialized=true;
    layout.previous=known();
    addGroups(layout,L"Tall",12,false);
    addGroups(layout,L"Far",14,true);
    const wstring first=L"TisTest.Tall0.0",last=L"TisTest.Far13.0";
    Menu menu(&layout);
    auto scene=menu.settle();
    expect(scene.limit>0 && scene.reach>0 && scene.offset==0 && scene.sideways==0,L"the layout does not exceed the screen both ways");
    const RECT home=scene.need(first).r;
    expect(scene.need(last).r.left>=scene.menu.right,L"the last column is on screen before scrolling");
    disjoint(scene);
    const POINT over{(scene.menu.left+scene.menu.right)/2,(scene.menu.top+scene.menu.bottom)/2};
    input::wheel(over,-2);
    until([&] {const auto now=menu.scene();return now.offset>0 && now.sideways==0;},L"the wheel alone scrolls down",8000);
    input::wheel(over,30);
    until([&] {return menu.scene().offset==0;},L"the wheel scrolls back up",8000);
    {
        input::Pressed shift(VK_SHIFT);
        input::wheel(over,-2);
        until([&] {const auto now=menu.scene();return now.sideways>0 && now.offset==0;},L"Shift and the wheel scroll sideways",8000);
        scene=menu.settle();
        expect(scene.need(first).r.left==home.left-scene.sideways && scene.need(first).r.top==home.top,L"the tiles did not follow the board sideways");
        input::wheel(over,-200);
        until([&] {const auto now=menu.scene();return now.sideways==now.reach;},L"the wheel reaches the last column",8000);
    }
    scene=menu.settle();
    expect(scene.need(last).r.right<=scene.menu.right && scene.need(last).r.left>scene.menu.left,L"the last column is not on screen at the end");
    // Without sideways scrolling, the columns past the screen stand under the last one.
    HWND settings=openSettings(menu);
    nextTab(settings);
    tick(settings,SCROLL_HORIZONTAL,false);
    saveSettings(settings);
    until([&] {const auto now=menu.settle();return now.reach==0 && now.sideways==0 && now.limit>0;},L"the menu no longer scrolls sideways",8000);
    scene=menu.settle();
    expect(scene.need(first).r.left==home.left,L"the board did not come back to its place");
    for (const auto& tile:scene.tiles) expect(tile.r.right<=scene.menu.right,L"tile "+tile.id+L" is past the right edge");
    expect(!menu.saved().style.scrollHorizontal && menu.saved().style.scrollVertical,L"the setting was not saved");
    // Without any scrolling, everything is on screen.
    settings=openSettings(menu);
    nextTab(settings);
    tick(settings,SCROLL_VERTICAL,false);
    saveSettings(settings);
    until([&] {const auto now=menu.settle();return now.reach==0 && now.limit==0;},L"the menu no longer scrolls at all",8000);
    scene=menu.settle();
    expect(scene.tiles.size()==52,L"tiles are missing");
    for (const auto& tile:scene.tiles) expect(tile.r.right<=scene.menu.right && tile.r.bottom<=scene.menu.bottom && tile.r.top>=scene.menu.top,L"tile "+tile.id+L" is not on screen");
    disjoint(scene);
    expect(!menu.saved().style.scrollVertical,L"the second setting was not saved");
}
// More groups than the screen holds: the wheel scrolls the menu down and back.
void wheelScroll() {
    auto layout=fixture();
    layout.groups[0].column=0;
    layout.groups[1].column=0;
    addGroups(layout,L"Tall",12,false);
    Menu menu(&layout);
    auto scene=menu.settle();
    expect(scene.limit>0 && scene.offset==0,L"fourteen stacked groups do not exceed the screen");
    const int top=scene.need(A1).r.top;
    disjoint(scene);
    const POINT over{(scene.menu.left+scene.menu.right)/2,(scene.menu.top+scene.menu.bottom)/2};
    input::wheel(over,-3);
    until([&] {return menu.scene().offset>0;},L"the wheel scrolls down",8000);
    scene=menu.settle();
    expect(scene.need(A1).r.top<top,L"the tiles did not move up");
    input::wheel(over,30);
    until([&] {return menu.scene().offset==0;},L"the wheel scrolls back to the top",8000);
    expect(menu.settle().need(A1).r.top==top,L"the tiles did not come back to their place");
}

// The picture of a tile is chosen in the icon picker. The file dialog of Windows shows inside
// the picker, not as a window of its own, and opens on the picture in use. Another picture is
// chosen there, then the tile goes back to its own.
void iconPicker() {
    const TestFolder pictures;
    const KeptFile journal(knownFolder(FOLDERID_Documents)/L"TileinStart-diagnostic.log");
    const PickerMemory memory;
    auto layout=fixture();
    layout.groups[0].tiles[0].image=pictures.first.wstring();
    Menu menu(&layout);
    HWND editor=openEditor(menu,A1);
    input::doubleClick(middle(GetDlgItem(editor,PREVIEW)));
    HWND picker=nullptr;
    until([&] {picker=dialog(menu,PickerTabs);return picker!=nullptr;},L"a double click on the picture opens the icon picker",15000);
    until([&] {return inside(picker,L"SHELLDLL_DefView") && dialogsShown(menu)==2;},L"the file dialog of Windows shows inside the picker",20000);
    const HWND apply=GetDlgItem(picker,IDOK),size=GetDlgItem(picker,PickerResolution);
    until([&] {return IsWindowEnabled(apply) && textOf(size).find(L"32 \u00d7 32")!=wstring::npos;},L"the picker opens on the picture in use",15000);
    // The picker takes the size its file dialog asks for: the list is aimed at once it stands still.
    RECT files{};
    until([&] {
        RECT now{},frame{};
        GetWindowRect(inside(picker,L"SHELLDLL_DefView"),&now);
        GetWindowRect(picker,&frame);
        const bool still=EqualRect(&now,&files)!=FALSE && now.left>=frame.left && now.right<=frame.right && now.bottom<=frame.bottom && now.right-now.left>120;
        files=now;
        return still;
    },L"the list of files stands still inside the picker",15000,true);
    // A click on the empty part of the list gives it the keyboard; typing a name selects the file.
    input::click({files.right-40,files.bottom-40});
    input::type(L"other");
    until([&] {return IsWindowEnabled(apply) && textOf(size).find(L"64 \u00d7 64")!=wstring::npos;},L"typing its name selects the other picture",15000);
    expect(dialogsShown(menu)==2,L"the file dialog left the picker");
    press(picker,IDOK);
    until([&] {return textOf(GetDlgItem(editor,IMAGEPATH)).find(L"other")!=wstring::npos && IsWindowEnabled(GetDlgItem(editor,RESETICON));},
          L"the editor names the chosen picture",8000);
    press(editor,IDOK);
    until([&] {return same(savedTile(menu,A1).image,pictures.second.wstring());},L"the chosen picture is saved",8000);
    editor=openEditor(menu,A1);
    input::click(middle(GetDlgItem(editor,RESETICON)));
    until([&] {return !IsWindowEnabled(GetDlgItem(editor,RESETICON));},L"the reset button gives the tile its own picture back",8000);
    press(editor,IDOK);
    until([&] {return savedTile(menu,A1).image.empty();},L"the return to its own picture is saved",8000);
}
// The editor of a tile: what is typed and chosen there is saved and shown by the menu, Cancel
// keeps nothing, and a button takes the tile back to the general settings.
void tileEditor() {
    const auto layout=fixture();
    Menu menu(&layout);
    HWND editor=openEditor(menu,A1);
    expect(!IsWindowEnabled(GetDlgItem(editor,PLATE_TILE)),L"an application that declares no background offers to replace it");
    replaceText(GetDlgItem(editor,TITLE),L"Renamed");
    replaceText(GetDlgItem(editor,HEX_COLOR),L"#E01020");
    expect(slide(GetDlgItem(editor,ALPHA_CTL),VK_HOME)==0,L"the transparency does not start at zero");
    const int zoom=slide(GetDlgItem(editor,ZOOM),VK_END);
    turnTo(GetDlgItem(editor,TRIM_TILE),BST_CHECKED);
    press(editor,IDOK);
    // The menu saves once the editor has closed: the file is waited for, as after every dialog.
    until([&] {
        const auto tile=savedTile(menu,A1);
        return tile.title==L"Renamed" && tile.color==0xE01020 && tile.opacity==100 && tile.scale==zoom && tile.trim==1;
    },L"what was chosen is saved",8000);
    menu.show();
    input::glide(menu.rest());
    until([&] {const auto now=menu.settle();return now.need(A1).title==L"Renamed" && plateShows(now.need(A1).r,0xE01020);},
          L"the tile shows its new name and colour",8000);
    editor=openEditor(menu,A1);
    replaceText(GetDlgItem(editor,TITLE),L"Unwanted");
    press(editor,IDCANCEL);
    expect(savedTile(menu,A1).title==L"Renamed",L"Cancel saved the name");
    menu.show();
    expect(menu.settle().need(A1).title==L"Renamed",L"Cancel left the name on the tile");
    editor=openEditor(menu,A1);
    input::click(middle(GetDlgItem(editor,RESET_TILE)));
    until([&] {return textOf(GetDlgItem(editor,TITLE))==L"A1";},L"the reset shows the name of the application again",8000);
    press(editor,IDOK);
    until([&] {
        const auto tile=savedTile(menu,A1);
        return tile.title==L"A1" && tile.opacity<0 && tile.scale==0 && tile.trim==UseGlobal;
    },L"the tile goes back to the general settings",8000);
}
// No tile stands over another.
void apart(const Scene& scene) {
    for (const auto& a:scene.tiles) for (const auto& b:scene.tiles) expect(&a==&b || !overlap(a.r,b.r),L"tiles "+a.id+L" and "+b.id+L" overlap");
}
// The size of a tile, in its editor: how many places it spans across and down. The zoom may go
// as far as the smaller of the two allows, and a tile that gets smaller brings its zoom down.
void tileSize() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    const RECT one=scene.need(A1).r;
    const int step=scene.need(A2).r.left-one.left,side=one.right-one.left;
    // A tile that spans so many places, give or take the rounding of one pixel.
    const auto spans=[&](const RECT& r,int across,int down) {
        return std::abs(r.right-r.left-((across-1)*step+side))<=1 && std::abs(r.bottom-r.top-((down-1)*step+side))<=1;
    };
    HWND editor=openEditor(menu,A1);
    const HWND width=GetDlgItem(editor,WIDTH_CTL),height=GetDlgItem(editor,HEIGHT_CTL),zoom=GetDlgItem(editor,ZOOM);
    const auto limit=[&] {return static_cast<int>(SendMessageW(zoom,TBM_GETRANGEMAX,0,0));};
    const auto position=[&] {return static_cast<int>(SendMessageW(zoom,TBM_GETPOS,0,0));};
    expect(textOf(width)==L"1" && textOf(height)==L"1" && limit()==100,L"a tile does not start on one place, with a zoom of 100 at most");
    // Wider only: its smaller side is still one place.
    replaceText(width,L"2");
    expect(limit()==100,L"a tile two places wide and one tall allows more than a zoom of 100");
    replaceText(height,L"2");
    until([&] {return limit()==200;},L"two places each way allow a zoom of 200",8000);
    expect(slide(zoom,VK_END)==200,L"the zoom does not reach 200");
    // One place fewer down: the zoom comes down to the 100 that this size allows, no further.
    replaceText(height,L"1");
    until([&] {return limit()==100 && position()==100;},L"a smaller tile brings its zoom down to its limit",8000);
    // Taller again: the limit follows the smaller side, and the zoom is given nothing back.
    replaceText(height,L"3");
    until([&] {return limit()==200 && position()==100;},L"a larger tile keeps the zoom it had",8000);
    // A size out of range is not taken, and the field left on it shows the size in use again.
    replaceText(width,L"7");
    expect(limit()==200,L"a width of 7 was taken");
    input::key(VK_TAB);
    until([&] {return textOf(width)==L"2";},L"the field left on 7 shows the width in use",8000);
    press(editor,IDOK);
    until([&] {const auto tile=savedTile(menu,A1);return tile.width==2 && tile.height==3 && tile.scale==100;},L"the size and the zoom are saved",8000);
    menu.show();
    input::glide(menu.rest());
    until([&] {return spans(menu.settle().need(A1).r,2,3);},L"the tile spans two places by three",8000);
    scene=menu.settle();
    apart(scene);
    disjoint(scene);
    expect(scene.need(A1).r.left==one.left && scene.need(A1).r.top==one.top,L"the tile left its place");
    expect(scene.need(A2).r.left==one.left+2*step && scene.need(A2).r.top==one.top && spans(scene.need(A2).r,1,1),L"the next tile is not beside the large one");
    // Cancel keeps nothing, in the file or in the menu.
    editor=openEditor(menu,A1);
    replaceText(GetDlgItem(editor,WIDTH_CTL),L"1");
    press(editor,IDCANCEL);
    expect(savedTile(menu,A1).width==2,L"Cancel saved the width");
    menu.show();
    input::glide(menu.rest());
    expect(spans(menu.settle().need(A1).r,2,3),L"Cancel left the tile narrower in the menu");
    // The general settings give the tile one place back.
    editor=openEditor(menu,A1);
    input::click(middle(GetDlgItem(editor,RESET_TILE)));
    until([&] {return textOf(GetDlgItem(editor,WIDTH_CTL))==L"1" && textOf(GetDlgItem(editor,HEIGHT_CTL))==L"1";},L"the reset gives the tile one place back",8000);
    press(editor,IDOK);
    until([&] {const auto tile=savedTile(menu,A1);return tile.width==1 && tile.height==1;},L"the return to one place is saved",8000);
    menu.show();
    input::glide(menu.rest());
    until([&] {return spans(menu.settle().need(A1).r,1,1);},L"the tile is back on one place",8000);
}
// A tile of several places is moved by any of them and lands by its top left one. On places
// that are all free nothing else moves.
void moveSizedTile() {
    auto layout=fixture();
    layout.groups[0].tiles[0].width=layout.groups[0].tiles[0].height=2;
    Menu menu(&layout);
    auto scene=menu.settle();
    const RECT a1=scene.need(A1).r,a2=scene.need(A2).r,a3=scene.need(A3).r,a4=scene.need(A4).r;
    const int step=a3.top-a2.top,side=a2.right-a2.left;
    expect(step>0 && a2.left==a1.left+2*step && a2.top==a1.top && a3.left==a2.left && a4.left==a1.left && a4.top==a1.top+2*step,
           L"Alpha is not laid out around its large tile");
    apart(scene);
    // Taken by its bottom right place and carried to the third place of the fourth row: its
    // top left place is then the second of the third row, beside A4.
    const RECT taken{a1.left+step,a1.top+step,a1.right,a1.bottom};
    input::drag(taken,{a1.left+2*step+side/2,a1.top+3*step+side/2});
    until([&] {const RECT r=menu.settle().need(A1).r;return r.left==a1.left+step && r.top==a1.top+2*step;},L"the large tile lands by its top left place",8000);
    scene=menu.settle();
    apart(scene);
    disjoint(scene);
    const auto same=[](const RECT& a,const RECT& b) {return EqualRect(&a,&b)!=FALSE;};
    expect(same(scene.need(A2).r,a2) && same(scene.need(A3).r,a3) && same(scene.need(A4).r,a4),L"another tile moved");
    expect(scene.need(A1).r.right-scene.need(A1).r.left==a1.right-a1.left && scene.need(A1).r.bottom-scene.need(A1).r.top==a1.bottom-a1.top,L"the tile changed size");
    const auto saved=menu.saved();
    expect(saved.groups[0].tiles.size()==4 && saved.groups[0].tiles[3].app.id==A1 && saved.groups[0].tiles[3].width==2 && saved.groups[0].tiles[3].height==2,
           L"the move of the large tile was not saved");
}
// A tile inside a folder has a size too. The open folder shows it, and the tiles that follow
// go on to the next places where they fit.
void sizeInFolder() {
    auto layout=fixture();
    for (int i=0;i<3;++i) layout.merge(0,1,0,0);
    Menu menu(&layout);
    // Opens the folder when it is closed, and gives its tiles once they stand still.
    const auto opened=[&] {
        menu.show();
        if (!menu.settle().folderOpen) {
            const auto scene=menu.settle();
            const Scene::Tile* made=nullptr;
            for (const auto& t:scene.tiles) if (t.folder) made=&t;
            if (!made) fail(L"the folder is not on screen");
            input::click(centre(made->r));
        }
        until([&] {const auto now=menu.scene();return now.folderOpen && now.children.size()==4;},L"the folder opens on its four tiles",8000);
        return menu.settle().children;
    };
    auto children=opened();
    expect(children[0].id==A1 && children[1].r.top==children[0].r.top && children[1].r.left>children[0].r.left,L"the tiles of the folder do not start on one row");
    input::rightClick(centre(children[0].r));
    awaitPopup();
    input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    HWND editor=nullptr;
    until([&] {editor=dialog(menu,TITLE);return editor!=nullptr;},L"the editor of the tile opens",10000);
    expect(IsWindowEnabled(GetDlgItem(editor,WIDTH_CTL)) && IsWindowEnabled(GetDlgItem(editor,HEIGHT_CTL)),L"the size of a tile in a folder cannot be set");
    replaceText(GetDlgItem(editor,WIDTH_CTL),L"2");
    replaceText(GetDlgItem(editor,HEIGHT_CTL),L"2");
    until([&] {return SendMessageW(GetDlgItem(editor,ZOOM),TBM_GETRANGEMAX,0,0)==200;},L"two places each way allow a zoom of 200 in a folder too",8000);
    press(editor,IDOK);
    until([&] {const auto tile=savedTile(menu,A1);return tile.width==2 && tile.height==2;},L"the size of the tile of the folder is saved",8000);
    // Three tiles to a row: A1 on two places each way, A2 and A3 beside it, A4 under it.
    children=opened();
    const RECT large=children[0].r,beside=children[1].r,under=children[2].r,last=children[3].r;
    const int step=under.top-beside.top,side=beside.right-beside.left;
    expect(step>0 && std::abs(large.right-large.left-(step+side))<=1 && std::abs(large.bottom-large.top-(step+side))<=1,L"the tile does not span two places each way in the folder");
    expect(beside.left==large.left+2*step && beside.top==large.top && under.left==beside.left,L"A2 and A3 are not beside the large tile");
    expect(last.left==large.left && last.top==large.top+2*step,L"A4 is not under the large tile");
    for (const auto& a:children) for (const auto& b:children) expect(&a==&b || !overlap(a.r,b.r),L"tiles "+a.id+L" and "+b.id+L" overlap in the folder");
}
// A click on the title of a group edits it. Enter keeps the new name, a name already taken is
// refused, and Escape keeps the old one without closing the menu. Several groups can go without one.
void renameGroup() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::click(centre(scene.group(L"Alpha").r));
    until([&] {return menu.scene().editing;},L"a click on a title edits it",8000);
    input::type(L"Gamma");
    input::key(VK_RETURN);
    until([&] {return !menu.scene().editing;},L"Enter ends the edit",8000);
    scene=menu.settle();
    expect(scene.groups.size()==2 && scene.group(L"Gamma").index==0,L"the group does not show its new name");
    expect(menu.saved().groups[0].name==L"Gamma",L"the new name was not saved");
    input::click(centre(scene.group(L"Gamma").r));
    until([&] {return menu.scene().editing;},L"a second click edits the title again",8000);
    input::type(L"Beta");
    input::key(VK_RETURN);
    Sleep(500);
    expect(menu.scene().editing,L"the name of another group was accepted");
    input::key(VK_ESCAPE);
    until([&] {return !menu.scene().editing;},L"Escape ends the edit",8000);
    scene=menu.settle();
    expect(scene.visible,L"Escape closed the menu with the edit");
    expect(scene.group(L"Gamma").index==0 && menu.saved().groups[0].name==L"Gamma" && menu.saved().groups[1].name==L"Beta",L"a refused name changed the groups");
    const auto retitle=[&](int index,const wchar_t* name) {
        input::click(centre(menu.settle().groups.at(index).r));
        until([&] {return menu.scene().editing;},L"a click where a title stands edits it",8000);
        input::key(VK_DELETE); // All of the text is selected.
        if (*name) input::type(name);
        input::key(VK_RETURN);
        until([&] {return !menu.scene().editing;},L"Enter ends the edit, with or without a name",8000);
    };
    retitle(0,L"");
    retitle(1,L"");
    auto saved=menu.saved();
    expect(saved.groups.size()==2 && untitled(saved.groups[0].name) && untitled(saved.groups[1].name),L"the two groups still have a title");
    menu.settle();
    screenshot(results/L"group-untitled.png"); // The mouse is still where the second title was.
    retitle(1,L"Beta");
    saved=menu.saved();
    expect(untitled(saved.groups[0].name) && saved.groups[1].name==L"Beta",L"a group without a title did not get one again");
}
// A tile dropped in an empty column starts a group of its own there.
void newGroup() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    RECT last=scene.groups[0].r;
    for (const auto& group:scene.groups) if (group.r.left>last.left) last=group.r;
    const POINT empty{last.right+(last.right-last.left)/2,last.top+(last.bottom-last.top)*2};
    expect(empty.x<scene.menu.right-20,L"the screen has no empty column after the groups");
    input::drag(scene.need(A4).r,empty);
    until([&] {return menu.settle().groups.size()==3;},L"the drop starts a third group",8000);
    scene=menu.settle();
    const auto& made=scene.need(A4);
    wstring name;
    for (const auto& group:scene.groups) if (group.index==made.group) name=group.name;
    expect(name!=L"Alpha" && name!=L"Beta" && !name.empty(),L"the tile is not in a group of its own");
    expect(scene.order(name)==L"TisTest.A4+0 " && scene.order(L"Alpha")==L"TisTest.A1+0 TisTest.A2+0 TisTest.A3+0 ",L"the groups do not hold the expected tiles");
    expect(made.r.left>last.left,L"the new group is not in the column where the tile was dropped");
    disjoint(scene);
    const auto saved=menu.saved();
    const int index=saved.index(name);
    expect(saved.groups.size()==3 && index>=0 && saved.groups[static_cast<size_t>(index)].tiles.size()==1 &&
           saved.groups[static_cast<size_t>(index)].tiles[0].app.id==A4,L"the new group was not saved");
}
// A group taken by its title and dropped on the top of another one stands before it.
void moveGroup() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::drag(scene.group(L"Beta").r,centre(scene.group(L"Alpha").r));
    until([&] {return menu.settle().group(L"Beta").index==0;},L"Beta comes before Alpha",8000);
    scene=menu.settle();
    const RECT alpha=scene.group(L"Alpha").r,beta=scene.group(L"Beta").r;
    expect(beta.left<alpha.left || (beta.left==alpha.left && beta.top<alpha.top),L"Beta is not shown before Alpha");
    expect(scene.order(L"Alpha")==L"TisTest.A1+0 TisTest.A2+0 TisTest.A3+0 TisTest.A4+0 " && scene.order(L"Beta")==L"TisTest.B1+0 TisTest.B2+0 ",
           L"the move changed the tiles of a group");
    disjoint(scene);
    const auto saved=menu.saved();
    expect(saved.groups.size()==2 && saved.groups[0].name==L"Beta" && saved.groups[1].name==L"Alpha",L"the new order of the groups was not saved");
}
// A window on screen, of that kind or of any, whose title holds the text.
HWND windowTitled(const wchar_t* type,const wstring& part) {
    for (HWND window=nullptr;(window=FindWindowExW(nullptr,window,type,nullptr))!=nullptr;) {
        wchar_t title[512]{};
        if (IsWindowVisible(window) && GetWindowTextW(window,title,ARRAYSIZE(title)) && wstring(title).find(part)!=wstring::npos) return window;
    }
    return nullptr;
}
// The down arrow takes the selection of the search to the row of that identifier.
void selectRow(const Menu& menu,const wstring& id) {
    for (int presses=0;;++presses) {
        const auto now=menu.settle();
        const auto* row=now.row(id);
        expect(row!=nullptr,L"the row left the results");
        if (row->selected) return;
        expect(presses<now.found,L"the down arrow never reaches the row");
        input::key(VK_DOWN,true);
        until([&] {return menu.scene().text!=now.text;},L"the down arrow moves the selection",8000);
    }
}
// The arrows choose a result of the search and Enter starts it: here a program typed as a command.
void searchLaunch() {
    expect(running(L"charmap.exe").empty(),L"Character Map is already running: it is left alone");
    const auto layout=fixture();
    Menu menu(&layout);
    menu.front();
    input::type(L"charmap");
    const wstring command=L"command:charmap";
    until([&] {const auto now=menu.scene();return now.searching && now.row(command);},L"the search offers charmap as a command",15000);
    selectRow(menu,command);
    input::key(VK_RETURN);
    startedThenClosed(menu,L"charmap.exe",L"Character Map");
}
// A tile held at an edge of the menu scrolls it: a tile reaches a group that was below the
// screen, another one a column that was past its right edge.
void dragPastTheScreen() {
    Layout layout;
    layout.initialized=true;
    layout.previous=known();
    addGroups(layout,L"Tall",12,false);
    addGroups(layout,L"Far",14,true);
    Menu menu(&layout);
    auto scene=menu.settle();
    expect(scene.limit>0 && scene.reach>0,L"the layout does not exceed the screen both ways");
    const wstring down=L"TisTest.Tall0.0",aside=L"TisTest.Tall1.0";
    expect(scene.group(L"Tall11").r.top>=scene.menu.bottom,L"the last group of the column is on screen before scrolling");
    input::dragVia(scene.need(down).r,{centre(scene.need(down).r).x,scene.menu.bottom-5},
        [&] {const auto now=menu.scene();return now.dragging && now.offset>0 && now.offset>=now.limit;},L"a tile held at the bottom edge scrolls the menu to its end",
        [&] {return centre(menu.scene().group(L"Tall11").r);});
    until([&] {return menu.settle().order(L"Tall11")==L"TisTest.Tall11.0+0 TisTest.Tall11.1+0 TisTest.Tall0.0+0 ";},L"the tile joins the group that was below the screen",8000);
    const POINT over{(scene.menu.left+scene.menu.right)/2,(scene.menu.top+scene.menu.bottom)/2};
    input::wheel(over,60);
    until([&] {return menu.scene().offset==0;},L"the wheel scrolls back to the top",8000);
    scene=menu.settle();
    expect(scene.group(L"Far13").r.left>=scene.menu.right,L"the last column is on screen before scrolling");
    input::dragVia(scene.need(aside).r,{scene.menu.right-5,centre(scene.need(aside).r).y},
        [&] {const auto now=menu.scene();return now.dragging && now.sideways>0 && now.sideways>=now.reach;},L"a tile held at the right edge scrolls the menu to its last column",
        [&] {
            const auto now=menu.scene();
            const POINT title=centre(now.group(L"Far13").r);
            expect(title.x>now.menu.left && title.x<now.menu.right,L"the last column is not on screen at the end");
            return title;
        });
    until([&] {return menu.settle().order(L"Far13")==L"TisTest.Far13.0+0 TisTest.Far13.1+0 TisTest.Tall1.0+0 ";},L"the tile joins the group that was past the right edge",8000);
    const auto saved=menu.saved();
    const int low=saved.index(L"Tall11"),right=saved.index(L"Far13");
    expect(low>=0 && right>=0 && saved.groups[static_cast<size_t>(low)].tiles.size()==3 && saved.groups[static_cast<size_t>(right)].tiles.size()==3 &&
           saved.groups[static_cast<size_t>(right)].tiles[2].app.id==aside,L"the two moves were not saved");
    disjoint(menu.settle());
}
// The list of applications opens from the side bar and shows the applications of Windows. The
// menu of an application pins it: the list closes and its tile joins the group of new tiles.
void applicationsList() {
    const auto layout=fixture();
    Menu menu(&layout);
    auto scene=menu.settle();
    input::click(centre(scene.side(L"applications").r));
    const auto firstApplication=[](const Scene& now) {
        for (const auto& row:now.branches) if (row.kind==2) return &row;
        return static_cast<const Scene::Branch*>(nullptr);
    };
    until([&] {const auto now=menu.scene();return now.drawer && firstApplication(now);},L"the list shows the applications of Windows",30000);
    scene=menu.settle();
    expect(scene.drawer && firstApplication(scene),L"the list of applications did not stay open");
    for (const auto& row:scene.branches) expect(row.r.left>=scene.menu.left && row.r.right<=scene.menu.right && row.r.bottom<=scene.menu.bottom,L"a line of the list is outside the menu");
    const auto chosen=*firstApplication(scene);
    say(L"   pins "+chosen.title+L" ("+chosen.id+L")");
    input::rightClick(centre(chosen.r));
    awaitPopup(30000); // Windows builds this menu from what the application declares: it is not always at once.
    input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    until([&] {const auto now=menu.settle();return !now.drawer && now.tile(chosen.id);},L"pinning closes the list and shows the tile",15000);
    scene=menu.settle();
    const auto& tile=scene.need(chosen.id);
    wstring name;
    for (const auto& group:scene.groups) if (group.index==tile.group) name=group.name;
    expect(name==L"New",L"the tile is in group \""+name+L"\", not in the group of new tiles");
    expect(tile.r.top>=scene.menu.top && tile.r.bottom<=scene.menu.bottom && tile.r.right<=scene.menu.right,L"the new tile is not on screen");
    const auto saved=menu.saved();
    const int index=saved.index(name);
    expect(index>=0 && saved.groups[static_cast<size_t>(index)].tiles.size()==1 && same(saved.groups[static_cast<size_t>(index)].tiles[0].app.id,chosen.id),
           L"the pinned application was not saved");
}
// What the settings change is shown by the menu and saved: the tiles to a row, the general colour
// of the tiles and the size of their pictures, the language.
void settingsEffects() {
    auto layout=fixture();
    layout.style.language=L"fr";
    Menu menu(&layout);
    auto scene=menu.settle();
    expect(scene.need(A4).r.top>scene.need(A1).r.top,L"Alpha is not laid out three tiles to a row");
    HWND settings=openSettings(menu);
    const wstring french=textOf(settings);
    selectTab(settings,1);
    const HWND columns=GetDlgItem(settings,COLUMNS_CTL);
    input::click(middle(columns));
    input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    until([&] {return SendMessageW(columns,CB_GETCURSEL,0,0)==1;},L"the list chooses four tiles to a row",8000);
    saveSettings(settings);
    menu.show();
    until([&] {const auto now=menu.settle();return now.need(A4).r.top==now.need(A1).r.top && now.need(A4).r.left>now.need(A1).r.left;},L"four tiles stand on one row",8000);
    expect(menu.saved().style.columns==4,L"the tiles to a row were not saved");
    settings=openSettings(menu);
    selectTab(settings,2);
    replaceText(GetDlgItem(settings,HEX_COLOR),L"#20C040");
    expect(slide(GetDlgItem(settings,ALPHA_CTL),VK_HOME)==0,L"the transparency does not start at zero");
    const int zoom=slide(GetDlgItem(settings,ZOOM),VK_END);
    saveSettings(settings);
    menu.show();
    input::glide(menu.rest());
    until([&] {const auto now=menu.settle();return plateShows(now.need(A1).r,0x20C040) && plateShows(now.need(B2).r,0x20C040);},L"the tiles take the general colour",8000);
    auto style=menu.saved().style;
    expect(style.tileColor==0x20C040 && style.opacity==100 && style.zoom==zoom,L"the colour and the size were not saved");
    settings=openSettings(menu);
    input::click(middle(GetDlgItem(settings,LANGUAGE_CTL)));
    input::type(L"e");
    input::key(VK_RETURN);
    saveSettings(settings);
    until([&] {return menu.saved().style.language==L"en";},L"English is saved as the language",8000);
    settings=openSettings(menu);
    const wstring english=textOf(settings);
    expect(!english.empty() && english!=french,L"the settings still show \""+english+L"\" after the change of language");
    press(settings,IDCANCEL);
}
// An entry of a list, by the keyboard: the list goes to its first entry, then down.
void chooseEntry(HWND list,int entry) {
    expect(list && IsWindowVisible(list),L"the list is not shown");
    input::click(middle(list));
    input::key(VK_HOME,true);
    for (int i=0;i<entry;++i) input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    until([&] {return SendMessageW(list,CB_GETCURSEL,0,0)==entry;},L"the list chooses its entry",8000);
}
// Real notifications, in the notification centre of Windows: nothing shows until the settings ask
// for them. Then their number is on the tile, with the last message on a wide one, a folder adds
// up those of its tiles, and a tile can have a setting of its own. Clearing them from the menu of
// the tile removes them from Windows too, and leaves those of the other tiles.
void tileNotifications() {
    const Announcer first(A1),second(B2);
    first.send(L"First",L"one");
    first.send(L"Second",L"two");
    second.send(L"Third",L"three");
    auto layout=fixture();
    layout.find(A1)->width=2;
    layout.merge(1,1,1,0);
    Menu menu(&layout);
    wstring folderId;
    const auto start=menu.settle();
    for (const auto& tile:start.tiles) if (tile.folder) folderId=tile.id;
    expect(!folderId.empty(),L"the prepared folder is not on screen");
    const auto shows=[&](int count,const wstring& message,int inFolder,const wstring& when) {
        until([&] {
            const auto now=menu.settle();
            const auto& tile=now.need(A1);
            return tile.notifications==count && tile.message==message && now.need(folderId).notifications==inFolder && !now.need(A2).notifications;
        },when,10000);
    };
    shows(0,{},0,L"without a choice of the user, no notification shows");
    HWND settings=openSettings(menu);
    selectTab(settings,3);
    chooseEntry(GetDlgItem(settings,NOTIFICATIONS_CTL),2);
    saveSettings(settings);
    until([&] {return menu.saved().style.notifications==ReadNotifications;},L"the choice is saved",8000);
    menu.show();
    shows(2,L"Second",1,L"the tile shows two notifications and the last message, and the folder shows one");
    HWND editor=openEditor(menu,A1);
    chooseEntry(GetDlgItem(editor,NOTIFICATIONS_CTL),2); // The general setting comes first.
    press(editor,IDOK);
    until([&] {return savedTile(menu,A1).notifications==CountNotifications;},L"the choice for the tile is saved",8000);
    menu.show();
    shows(2,{},1,L"the tile shows the number alone");
    // One that comes while the menu is open shows the next time.
    first.send(L"Fourth",L"four");
    PostMessageW(menu.window,WM_APP+10,0,0);
    until([&] {return !menu.scene().visible;},L"the menu hides",8000);
    menu.show();
    shows(3,{},1,L"the tile shows the notification that came since");
    // Under "Customize" and "Remove tile", and at the end of the menu of a folder.
    const auto clear=[&](const wstring& id,int entry) {
        input::rightClick(centre(menu.settle().need(id).r));
        awaitPopup();
        for (int i=0;i<entry;++i) input::key(VK_DOWN,true);
        input::key(VK_RETURN);
    };
    clear(A1,3);
    shows(0,{},1,L"the tile shows no notification once they are cleared");
    until([&] {return first.left()==0;},L"Windows does not have the cleared notifications any more",8000);
    expect(second.left()==1,L"clearing the notifications of a tile removed those of another");
    clear(folderId,4);
    shows(0,{},0,L"the folder shows no notification once they are cleared");
    until([&] {return second.left()==0;},L"Windows does not have the notifications of the folder any more",8000);
}
// A real player, known to Windows through its media controls: nothing shows until the settings ask
// for it. Then its tile shows what it plays, follows it while the menu is open, and its buttons
// pause it, resume it and go to the next track without closing the menu. The tile can have a
// setting of its own.
void playerTile() {
    const TestFolder files;
    const StartMenuShortcut shortcut(A1);
    SetCurrentProcessExplicitAppUserModelID(A1); // Windows 10 leaves it aside, and names the player by the file of its program.
    auto player=std::make_unique<Player>(files.first);
    auto layout=fixture();
    layout.find(A1)->width=2;
    Menu menu(&layout);
    const auto shows=[&](const wchar_t* title,bool playing,const wstring& when) {
        until([&] {
            const auto now=menu.settle();
            if (!now.visible) fail(L"the menu hides, although "+when);
            if (!title) return now.players.empty();
            return now.players.size()==1 && now.players[0].id==A1 && now.players[0].title==title && now.players[0].artist==L"Singer" && now.players[0].cover && now.players[0].playing==playing;
        },when,15000);
    };
    const auto choose=[&](bool wanted) {
        const HWND settings=openSettings(menu);
        selectTab(settings,3);
        tick(settings,PLAYING_STYLE,wanted);
        saveSettings(settings);
        until([&] {return menu.saved().style.playing==wanted;},L"the choice is saved",8000);
        menu.show();
    };
    const auto chooseOwn=[&](LRESULT state,int wanted) {
        const HWND editor=openEditor(menu,A1);
        turnTo(GetDlgItem(editor,PLAYING_TILE),state);
        press(editor,IDOK);
        until([&] {return savedTile(menu,A1).playing==wanted;},L"the choice for the tile is saved",8000);
        menu.show();
    };
    shows(nullptr,false,L"without a choice of the user, no player shows");
    choose(true);
    shows(L"First",true,L"the tile shows what the player plays");
    screenshot(results/L"player-shown.png");
    const auto press=[&](RECT Scene::Player::*button) {input::click(centre(menu.settle().players.at(0).*button));};
    press(&Scene::Player::toggle);
    shows(L"First",false,L"the button pauses the player");
    expect(!player->playing,L"the player was not paused");
    press(&Scene::Player::toggle);
    shows(L"First",true,L"the same button resumes it");
    expect(player->playing,L"the player was not resumed");
    press(&Scene::Player::next);
    shows(L"Second",true,L"the other button goes to the next track");
    player.reset();
    shows(nullptr,false,L"the tile is an ordinary one once the player has ended");
    // A player that comes just after the menu has opened, as one that waits until its own window is
    // no longer the active one. Windows 10 does not tell of it.
    PostMessageW(menu.window,WM_APP+10,0,0);
    until([&] {return !menu.scene().visible;},L"the menu hides",8000);
    PostMessageW(menu.window,WM_APP+10,0,0);
    until([&] {return menu.scene().visible;},L"the menu shows itself again");
    Sleep(300);
    player=std::make_unique<Player>(files.first);
    shows(L"First",true,L"the tile shows a player that has started");
    choose(false);
    shows(nullptr,false,L"no player shows once the settings do not want it");
    chooseOwn(BST_CHECKED,1);
    shows(L"First",true,L"the tile shows the track by a choice of its own");
    chooseOwn(BST_INDETERMINATE,UseGlobal);
    shows(nullptr,false,L"the tile follows the settings again");
    choose(true);
    shows(L"First",true,L"the tile shows the same track once the settings want it again");
}
// No text is cut in the settings or in the editors, in French and in English.
void dialogTexts() {
    for (const auto language:{L"fr",L"en"}) {
        auto layout=fixture();
        layout.style.language=language;
        layout.merge(1,1,1,0);
        const App widget{wstring(widgetPrefix)+L"TisTest",L"Widget",{}};
        layout.add(1,widget);
        Menu menu(&layout);
        const wstring in=wstring(L" in ")+language;
        int measured=0;
        HWND settings=openSettings(menu);
        for (int tab=0;tab<6;++tab) {
            if (tab) nextTab(settings);
            measured+=textsFit(settings,L"tab "+std::to_wstring(tab+1)+L" of the settings"+in);
            const HWND arrows=FindWindowExW(GetDlgItem(settings,STYLE_TABS),nullptr,L"msctls_updown32",nullptr);
            expect(!arrows || !IsWindowVisible(arrows),L"the tabs of the settings do not all fit"+in);
        }
        press(settings,IDCANCEL);
        HWND editor=openEditor(menu,A1);
        measured+=textsFit(editor,L"the editor of a tile"+in);
        press(editor,IDCANCEL);
        wstring folderId;
        const auto shown=menu.settle();
        for (const auto& tile:shown.tiles) if (tile.folder) folderId=tile.id;
        expect(!folderId.empty(),L"the prepared folder is not on screen");
        editor=openEditor(menu,folderId,2);
        measured+=textsFit(editor,L"the editor of a folder"+in);
        press(editor,IDCANCEL);
        editor=openEditor(menu,widget.id);
        measured+=textsFit(editor,L"the editor of a widget"+in);
        press(editor,IDCANCEL);
        say(L"   "+std::to_wstring(measured)+L" texts measured"+in);
    }
}
// The icon of a widget opens it in a window of its own, in the place of the menu, until another
// window comes to the front. No application offers this one: its name stands for its card. In
// full, the tile shows the widget itself.
void widgetWindow() {
    auto layout=fixture();
    const App widget{wstring(widgetPrefix)+L"TisTest",L"Widget",{}};
    layout.add(1,widget);
    Menu menu(&layout);
    const auto opened=[&] {
        const HWND window=windowOf(menu.process.dwProcessId,L"TileinStart.Widget");
        return window && IsWindowVisible(window)?window:nullptr;
    };
    const auto open=[&] {
        input::click(centre(menu.settle().need(widget.id).r));
        until([&] {const HWND window=opened();return window && window==GetForegroundWindow() && !menu.scene().visible;},L"the widget takes the place of the menu",8000);
    };
    open();
    RECT r{},inner{};
    GetWindowRect(opened(),&r);
    GetClientRect(opened(),&inner);
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    GetMonitorInfoW(MonitorFromWindow(opened(),MONITOR_DEFAULTTONEAREST),&screen);
    const auto& room=screen.rcWork;
    const double scale=GetDpiForWindow(opened())/96.;
    expect(std::abs(r.right-r.left-300*scale)<=1 && std::abs(r.bottom-r.top-462*scale)<=1,L"the widget does not open in its own size");
    expect(r.left>=room.left && r.top>=room.top && r.right<=room.right && r.bottom<=room.bottom,L"the widget leaves the work area");
    expect(inner.right==r.right-r.left && inner.bottom==r.bottom-r.top,L"the window of the widget has a frame");
    input::key(VK_ESCAPE);
    until([&] {return !opened();},L"Escape closes the widget",8000);
    expect(!menu.scene().visible,L"the menu comes back once the widget is closed");
    menu.show();
    open();
    menu.show();
    until([&] {return !opened() && menu.scene().visible;},L"the widget closes when another window comes to the front",8000);
    // It opens in the size chosen.
    HWND editor=openEditor(menu,widget.id);
    chooseEntry(GetDlgItem(editor,WIDGET_SIZE),0);
    press(editor,IDOK);
    until([&] {return savedTile(menu,widget.id).opens==0;},L"the size of the widget is saved",8000);
    menu.show();
    open();
    GetWindowRect(opened(),&r);
    expect(std::abs(r.bottom-r.top-146*scale)<=1,L"the widget does not open in its small size");
    menu.show();
    // In full, it takes two places across at least, and no window opens.
    editor=openEditor(menu,widget.id);
    const HWND width=GetDlgItem(editor,WIDTH_CTL);
    expect(IsDlgButtonChecked(editor,WIDGET_ICON)==BST_CHECKED && textOf(width)==L"1",L"a widget does not start as an icon on one place");
    SendMessageW(GetDlgItem(editor,WIDGET_FULL),BM_CLICK,0,0);
    until([&] {return textOf(width)==L"2" && textOf(GetDlgItem(editor,HEIGHT_CTL))==L"2";},L"a full widget takes two places each way",8000);
    expect(!IsWindowEnabled(GetDlgItem(editor,WIDGET_SIZE)),L"a full widget lets the size of its window be chosen");
    replaceText(width,L"1");
    input::key(VK_TAB);
    until([&] {return textOf(width)==L"2";},L"a full widget keeps two places across",8000);
    press(editor,IDOK);
    until([&] {const auto tile=savedTile(menu,widget.id);return tile.full && tile.width==2 && tile.height==2;},L"the full widget is saved",8000);
    menu.show();
    input::click(centre(menu.settle().need(widget.id).r));
    Sleep(600);
    expect(!opened() && menu.scene().visible,L"a full widget without a page does something when clicked");
}
// Hidden then shown again, the menu is where it was scrolled to. Closed then started again, it
// shows the layout it saved.
void restartKeepsLayout() {
    auto layout=fixture();
    layout.groups[0].column=0;
    layout.groups[1].column=0;
    addGroups(layout,L"Tall",12,false);
    Menu menu(&layout);
    auto scene=menu.settle();
    input::drag(scene.need(A1).r,centre(scene.group(L"Alpha").r));
    const wstring moved=L"TisTest.A2+0 TisTest.A3+0 TisTest.A4+0 TisTest.A1+0 ";
    until([&] {return menu.settle().order(L"Alpha")==moved;},L"A1 moves to the end of Alpha",8000);
    const POINT over{(scene.menu.left+scene.menu.right)/2,(scene.menu.top+scene.menu.bottom)/2};
    input::wheel(over,-3);
    until([&] {return menu.scene().offset>0;},L"the wheel scrolls down",8000);
    const int offset=menu.settle().offset;
    menu.front();
    input::key(VK_ESCAPE);
    until([&] {return !menu.scene().visible;},L"Escape hides the menu",8000);
    menu.show();
    expect(menu.settle().offset==offset,L"the menu did not keep its place while hidden");
    menu.restart();
    scene=menu.settle();
    expect(scene.groups.size()==14 && scene.order(L"Alpha")==moved && scene.order(L"Beta")==L"TisTest.B1+0 TisTest.B2+0 ",L"the menu does not show the layout it saved");
    expect(running(L"TileinStart.exe").size()==1,L"the menu does not run exactly once after its restart");
}
// Started a second time, the program leaves at once and the menu already running opens its settings.
void secondStart() {
    const auto layout=fixture();
    Menu menu(&layout);
    const auto again=startProgram(menu.id);
    const bool left=WaitForSingleObject(again.hProcess,10000)==WAIT_OBJECT_0;
    DWORD code=99;
    GetExitCodeProcess(again.hProcess,&code);
    // Started by this test: ended by it when it does not leave.
    if (!left) TerminateProcess(again.hProcess,99);
    CloseHandle(again.hThread);
    CloseHandle(again.hProcess);
    expect(left && code==0,L"the second program did not leave by itself with success");
    HWND settings=nullptr;
    until([&] {settings=dialog(menu,STYLE_TABS);return settings!=nullptr;},L"the menu already running opens its settings",10000);
    expect(running(L"TileinStart.exe").size()==1 && WaitForSingleObject(menu.process.hProcess,0)==WAIT_TIMEOUT,L"the first menu no longer runs alone");
    press(settings,IDCANCEL);
    menu.show();
    expect(menu.settle().tiles.size()==6,L"the menu lost tiles");
}
// A layout file that cannot be read is said so and kept as it is: the program leaves without writing.
void unreadableLayout() {
    const std::string broken="{ \"groups\": [ this is not a layout";
    Menu menu(broken);
    HWND message=nullptr;
    until([&] {
        message=windowOf(menu.process.dwProcessId,L"#32770",0xffff);
        return message!=nullptr || WaitForSingleObject(menu.process.hProcess,0)!=WAIT_TIMEOUT;
    },L"the program says that it cannot read the layout",15000);
    expect(message!=nullptr,L"the program left without a word");
    expect(textOf(GetDlgItem(message,0xffff)).find(L"layout.json")!=wstring::npos,L"the message does not name the file");
    expect(!windowOf(menu.process.dwProcessId,L"TileinStart.Menu"),L"the menu opened on a layout it cannot read");
    const HWND button=FindWindowExW(message,nullptr,L"Button",nullptr);
    expect(button!=nullptr,L"the message has no button");
    input::click(middle(button));
    expect(WaitForSingleObject(menu.process.hProcess,10000)==WAIT_OBJECT_0,L"the program stays after its message");
    DWORD code=0;
    GetExitCodeProcess(menu.process.hProcess,&code);
    expect(code==4,L"the program left with code "+std::to_wstring(code));
    std::ifstream kept(menu.profile/L"layout.json",std::ios::binary);
    expect(std::string((std::istreambuf_iterator<char>(kept)),std::istreambuf_iterator<char>())==broken,L"the layout file was changed");
}
// The libraries loaded in the menu that belong neither to Windows nor to the menu: extensions
// that other programs add to the Shell. Lower case, with their folders.
std::set<wstring> foreignLibraries(const Menu& menu) {
    std::set<wstring> found;
    wchar_t system[MAX_PATH]{};
    GetWindowsDirectoryW(system,ARRAYSIZE(system));
    wstring windows=system,own=application.parent_path().wstring();
    for (auto* text:{&windows,&own}) CharLowerBuffW(text->data(),static_cast<DWORD>(text->size()));
    HANDLE all=INVALID_HANDLE_VALUE;
    // Windows asks for another try while the list of libraries changes.
    for (int tries=0;tries<20 && all==INVALID_HANDLE_VALUE;++tries) {
        all=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,menu.process.dwProcessId);
        if (all==INVALID_HANDLE_VALUE && GetLastError()!=ERROR_BAD_LENGTH) break;
    }
    if (all==INVALID_HANDLE_VALUE) fail(L"the libraries of the menu cannot be listed, error "+std::to_wstring(GetLastError()));
    MODULEENTRY32W entry{};
    entry.dwSize=sizeof(entry);
    for (BOOL more=Module32FirstW(all,&entry);more;more=Module32NextW(all,&entry)) {
        wstring path=entry.szExePath;
        CharLowerBuffW(path.data(),static_cast<DWORD>(path.size()));
        if (path.rfind(windows,0)!=0 && path.rfind(own,0)!=0) found.insert(path);
    }
    CloseHandle(all);
    return found;
}
// The first reading of the pins of Windows brings extensions of the Shell into the menu: what
// other programs add to context menus. They stay when a reading ends. Each reading used to end
// by leaving COM, which unloaded them under a menu of a tile that they were still serving, and
// the program stopped. Checked when the first reading ends, then when another one ends while
// the menu of a tile is open: the entry chosen afterwards still opens the editor.
void readingKeepsExtensions() {
    const auto layout=fixture();
    Menu menu(&layout);
    std::set<wstring> brought;
    const auto note=[&] {for (const auto& library:foreignLibraries(menu)) brought.insert(library);};
    const auto kept=[&](const wstring& when) {
        const auto present=foreignLibraries(menu);
        wstring gone;
        for (const auto& library:brought) if (!present.count(library)) {
            gone+=L' ';
            gone+=library;
        }
        expect(gone.empty(),L"unloaded "+when+L":"+gone);
    };
    until([&] {
        note();
        const auto now=menu.scene();
        return now.readings>0 && !now.reading;
    },L"the readings of the start come to an end",60000);
    kept(L"when the first reading ended");
    wstring names;
    for (const auto& library:brought) {
        names+=L' ';
        names+=fs::path(library).filename().wstring();
    }
    say(brought.empty()?L"   no extension of another program came into the menu: nothing to keep on this machine":L"   extensions in the menu:"+names);
    menu.front();
    auto scene=menu.settle();
    input::glide(centre(scene.need(A1).r));
    const int before=menu.scene().readings;
    input::key(VK_F5,true);
    input::button(MOUSEEVENTF_RIGHTDOWN);
    Sleep(50);
    input::button(MOUSEEVENTF_RIGHTUP);
    awaitPopup();
    scene=menu.scene();
    expect(scene.reading && scene.readings==before,L"the reading ended before the menu of the tile opened: the case cannot tell");
    until([&] {
        note();
        return menu.scene().readings>before;
    },L"a reading ends while the menu of the tile is open",60000);
    const HWND popup=FindWindowW(L"#32768",nullptr);
    expect(popup && IsWindowVisible(popup),L"the menu of the tile closed when the reading ended");
    kept(L"when a reading ended under the menu of a tile");
    input::key(VK_DOWN,true);
    input::key(VK_RETURN);
    HWND editor=nullptr;
    until([&] {editor=dialog(menu,TITLE);return editor!=nullptr;},L"the entry chosen after the reading opens the editor",10000);
    press(editor,IDCANCEL);
    menu.show();
    expect(menu.settle().tiles.size()==6,L"the menu lost tiles");
}
// A path typed in the search and validated opens as Windows opens it: a folder in the file
// manager, a file in the program that reads its kind. Both are the same command.
void openTypedPath() {
    const TestFolder files;
    wchar_t reader[MAX_PATH]{};
    DWORD length=ARRAYSIZE(reader);
    expect(SUCCEEDED(AssocQueryStringW(ASSOCF_NONE,ASSOCSTR_EXECUTABLE,L".txt",nullptr,reader,&length)),L"Windows names no program for text files");
    const wstring program=fs::path(reader).filename().wstring();
    expect(running(program.c_str()).empty(),program+L" is already running: it is left alone");
    const auto layout=fixture();
    Menu menu(&layout);
    const auto validate=[&](const wstring& path) {
        menu.show();
        menu.front();
        input::type(path);
        const wstring id=L"command:"+path;
        until([&] {const auto now=menu.scene();return now.searching && now.query==path && now.row(id);},L"the search offers the path as a command",15000);
        selectRow(menu,id);
        input::key(VK_RETURN);
    };
    // The folder: a window of the file manager that names it.
    validate(files.folder.wstring());
    HWND shown=nullptr;
    until([&] {shown=windowTitled(L"CabinetWClass",files.folder.filename().wstring());return shown!=nullptr;},L"the file manager opens on the folder",20000);
    until([&] {return !menu.scene().visible;},L"the menu hides when the folder opens",8000);
    // Opened by this test: closed by it.
    PostMessageW(shown,WM_CLOSE,0,0);
    until([&] {return !IsWindow(shown);},L"the window of the folder closes",15000);
    // The file: a window that names it, of the program Windows gives for its kind.
    validate(files.note.wstring());
    until([&] {shown=windowTitled(nullptr,files.note.stem().wstring());return shown!=nullptr;},L"the file opens in a window that names it",20000);
    DWORD owner=0;
    GetWindowThreadProcessId(shown,&owner);
    expect(same(imageName(owner),program),L"the file opened in "+imageName(owner)+L", not in "+program);
    until([&] {return !menu.scene().visible;},L"the menu hides when the file opens",8000);
    // Opened by this test: closed by it. Control+W closes the page of a reader that would
    // otherwise show it again at its next start; a reader without pages is closed as a window.
    if (GetForegroundWindow()==shown) input::withControl('W');
    const auto asked=GetTickCount64();
    until([&] {
        if (IsWindow(shown) && GetTickCount64()-asked>1500) PostMessageW(shown,WM_CLOSE,0,0);
        return !IsWindow(shown);
    },L"the window of the file closes",15000);
    until([&] {return running(program.c_str()).empty();},program+L" leaves once its window is closed",15000);
}
// The wallpaper of Windows, changed for a test and put back when it ends. It is changed without
// a word to the windows: a program that follows it has to watch the settings of the desktop.
// Windows adds each wallpaper it is given to the recent pictures of its Settings: that list is
// put back too, as it was found in the registry of the user.
struct Wallpaper {
    static constexpr wchar_t recent[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Wallpapers";
    struct Picture {wstring name,path;bool listed=false;};
    wchar_t before[MAX_PATH]{};
    Picture pictures[5];
    Wallpaper() {
        expect(SystemParametersInfoW(SPI_GETDESKWALLPAPER,ARRAYSIZE(before),before,0)!=FALSE,L"Windows does not say what its wallpaper is");
        say(L"   wallpaper of Windows, put back at the end: \""+wstring(before)+L"\"");
        for (int i=0;i<5;++i) {
            auto& picture=pictures[i];
            picture.name=L"BackgroundHistoryPath"+std::to_wstring(i);
            wchar_t path[1024]{};
            DWORD size=sizeof(path)-sizeof(wchar_t);
            picture.listed=RegGetValueW(HKEY_CURRENT_USER,recent,picture.name.c_str(),RRF_RT_REG_SZ,nullptr,path,&size)==ERROR_SUCCESS;
            picture.path=path;
        }
    }
    Wallpaper(const Wallpaper&)=delete;
    Wallpaper& operator=(const Wallpaper&)=delete;
    ~Wallpaper() {
        SystemParametersInfoW(SPI_SETDESKWALLPAPER,0,before,SPIF_UPDATEINIFILE|SPIF_SENDCHANGE);
        for (const auto& picture:pictures) {
            if (picture.listed) RegSetKeyValueW(HKEY_CURRENT_USER,recent,picture.name.c_str(),REG_SZ,picture.path.c_str(),static_cast<DWORD>((picture.path.size()+1)*sizeof(wchar_t)));
            else RegDeleteKeyValueW(HKEY_CURRENT_USER,recent,picture.name.c_str());
        }
    }
    void set(const fs::path& file) const {
        wstring path=file.wstring();
        expect(SystemParametersInfoW(SPI_SETDESKWALLPAPER,0,path.data(),SPIF_UPDATEINIFILE)!=FALSE,L"Windows refuses the wallpaper of the test");
    }
};
// The background of the menu follows the picture it comes from. An image chosen in the settings
// and replaced on the disk is read again when the menu opens. The wallpaper of Windows, changed
// without a word to the windows, is read again while the menu is open: Windows tells the menu
// that the settings of the desktop changed.
void backgroundFollows() {
    const TestFolder files;
    constexpr unsigned red=0xE03030,blue=0x3060E0,green=0x30C060;
    // Away from the tiles: three quarters of the way across and down the menu.
    const auto ground=[](const Menu& menu) {
        const auto scene=menu.scene();
        return POINT{scene.menu.left+(scene.menu.right-scene.menu.left)*3/4,scene.menu.top+(scene.menu.bottom-scene.menu.top)*3/4};
    };
    auto layout=fixture();
    layout.style.wallpaper=true;
    layout.style.shade=0; // No tint over the picture: the screen shows its colour as it is.
    layout.style.image=files.first.wstring();
    {
        Menu menu(&layout);
        until([&] {return colourShows(ground(menu),red);},L"the menu shows the chosen image",15000);
        TestFolder::paint(files.first,48,Gdiplus::Color(255,48,96,224));
        menu.front();
        input::key(VK_ESCAPE);
        until([&] {return !menu.scene().visible;},L"Escape hides the menu",8000);
        menu.show();
        until([&] {return colourShows(ground(menu),blue);},L"opened again, the menu shows the image that replaced the chosen one",15000);
    }
    layout.style.image.clear();
    const Wallpaper desktop;
    desktop.set(files.second);
    Menu menu(&layout);
    until([&] {return colourShows(ground(menu),blue);},L"the menu shows the wallpaper of Windows",15000);
    TestFolder::paint(files.first,40,Gdiplus::Color(255,48,192,96));
    desktop.set(files.first);
    until([&] {return colourShows(ground(menu),green);},L"the open menu shows the wallpaper Windows was just given",15000);
    expect(menu.scene().visible,L"the menu closed when the wallpaper changed");
}
// The blur of the background. The slider of the settings blurs the picture behind the menu at
// once; Save keeps the blur and Cancel does not. The border between two colours spreads, what
// is far from it keeps its colour, and so does the edge of the menu.
void backgroundBlur() {
    const TestFolder files;
    constexpr unsigned red=0xE03030,blue=0x3060E0;
    TestFolder::halves(files.first,1600,900,{Gdiplus::Color(255,224,48,48),Gdiplus::Color(255,48,96,224)});
    auto layout=fixture();
    layout.style.wallpaper=true;
    layout.style.shade=0; // No tint over the picture: the screen shows its colours as they are.
    layout.style.image=files.first.wstring();
    Menu menu(&layout);
    // Low in the menu, away from the tiles and from the settings: far on each side of the border
    // between the colours, just past it, and at the bottom edge of the menu, where the picture ends.
    const auto scene=menu.settle();
    const int wide=scene.menu.right-scene.menu.left,low=scene.menu.top+(scene.menu.bottom-scene.menu.top)*7/8;
    const POINT farLeft{scene.menu.left+wide/8,low},farRight{scene.menu.left+wide*7/8,low},beside{scene.menu.left+wide/2+wide/50,low},edge{scene.menu.left+wide*7/8,scene.menu.bottom-2};
    const auto sides=[&] {return colourShows(farLeft,red) && colourShows(farRight,blue) && colourShows(edge,blue);};
    const auto sharp=[&] {return sides() && colourShows(beside,blue);};
    const auto soft=[&] {return sides() && !colourShows(beside,blue) && !colourShows(beside,red);};
    until(sharp,L"the menu shows the picture sharp",15000);
    HWND settings=openSettings(menu);
    selectTab(settings,4);
    expect(slide(GetDlgItem(settings,BLUR_CTL),VK_END)==100,L"the blur does not go up to 100");
    until(soft,L"the picture blurs behind the settings when the slider moves",15000);
    saveSettings(settings);
    menu.show();
    until(soft,L"the picture stays blurred once the settings are saved",15000);
    expect(menu.saved().style.blur==100,L"the blur was not saved");
    settings=openSettings(menu);
    selectTab(settings,4);
    expect(slide(GetDlgItem(settings,BLUR_CTL),VK_HOME)==0,L"the blur does not go down to zero");
    until(sharp,L"the picture comes back sharp when the slider is at zero",15000);
    press(settings,IDCANCEL);
    menu.show();
    until(soft,L"Cancel gives the blur back",15000);
    expect(menu.saved().style.blur==100,L"Cancel changed the saved blur");
}
// What Windows has of the window of the menu at an instant: whether it shows, where it stands,
// how opaque it is, and which part of it is not cut off.
struct Glimpse {
    bool visible=false,cut=false;
    RECT window{},seen{}; // seen: on the screen, the part that is shown when the rest is cut off.
    int alpha=255;
    double lasted=0; // Milliseconds from the first to the last look that found it so.
    bool operator==(const Glimpse& other) const {
        return visible==other.visible && cut==other.cut && alpha==other.alpha && EqualRect(&window,&other.window) && EqualRect(&seen,&other.seen);
    }
};
Glimpse glimpse(HWND window) {
    Glimpse now;
    for (;;) {
        RECT box{},again{};
        GetWindowRect(window,&now.window);
        const int kind=GetWindowRgnBox(window,&box);
        now.visible=IsWindowVisible(window)!=FALSE;
        now.alpha=255;
        COLORREF key=0;
        BYTE alpha=255;
        DWORD flags=0;
        if ((static_cast<DWORD>(GetWindowLongPtrW(window,GWL_EXSTYLE))&DWORD{WS_EX_LAYERED}) && GetLayeredWindowAttributes(window,&key,&alpha,&flags) &&
            (flags&DWORD{LWA_ALPHA})) now.alpha=alpha;
        GetWindowRect(window,&again);
        // It moved meanwhile: the place, the cut and the opacity would not go together.
        if (!EqualRect(&now.window,&again)) continue;
        now.cut=kind!=ERROR;
        if (now.cut) {
            now.seen=box;
            OffsetRect(&now.seen,now.window.left,now.window.top);
        }
        return now;
    }
}
// Watches the window, without a pause, until it has stayed as wanted for a quarter of a second.
// Gives each state it saw, in order.
std::vector<Glimpse> watch(HWND window,const std::function<bool(const Glimpse&)>& wanted,const wstring& what) {
    std::vector<Glimpse> seen;
    const auto start=GetTickCount64();
    ULONGLONG since=0;
    auto first=std::chrono::steady_clock::now();
    for (;;) {
        const auto now=glimpse(window);
        const auto instant=std::chrono::steady_clock::now();
        if (seen.empty() || !(seen.back()==now)) {
            seen.push_back(now);
            first=instant;
        } else seen.back().lasted=std::chrono::duration<double,std::milli>(instant-first).count();
        const auto tick=GetTickCount64();
        if (!wanted(now)) since=0;
        else if (!since) since=tick;
        else if (tick-since>=250) return seen;
        if (tick-start>8000) fail(L"timeout: "+what);
        SwitchToThread();
    }
}
// Whether Windows rounds the corners of a window that lets it: never on Windows 10, and not always
// on Windows 11. Seen on a small window put over the menu, at a place of that colour. "asked" says
// whether Windows can be asked for it.
bool windowsRounds(POINT over,unsigned colour,bool* asked=nullptr) {
    const HWND sample=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP|SS_BLACKRECT,over.x,over.y,60,60,nullptr,nullptr,nullptr,nullptr);
    expect(sample!=nullptr,L"no window to see how Windows draws corners");
    constexpr int round=2; // DWMWCP_ROUND
    const HRESULT known=DwmSetWindowAttribute(sample,33,&round,sizeof(round)); // DWMWA_WINDOW_CORNER_PREFERENCE
    if (asked) *asked=SUCCEEDED(known);
    ShowWindow(sample,SW_SHOWNOACTIVATE);
    UpdateWindow(sample);
    const COLORREF own=GetSysColor(COLOR_WINDOWFRAME);
    const unsigned inside=RGB(GetBValue(own),GetGValue(own),GetRValue(own));
    expect(inside!=colour,L"the colours of the menu and of the window are the same");
    until([&] {return colourShows({over.x+30,over.y+30},inside);},L"the window that shows how Windows draws corners",5000);
    const bool rounded=!colourShows(over,inside);
    DestroyWindow(sample);
    until([&] {return colourShows({over.x+30,over.y+30},colour);},L"the menu shows again",5000);
    return rounded;
}
// The animations of the menu, chosen in a list of the settings. A menu that fades becomes
// translucent on its way and stays where it is. A menu that slides goes a short way toward the
// taskbar, opaque, never over the taskbar, and what comes into view is drawn. The third does
// both. Whichever it is, the open menu stands whole on the work area, as it was before. One that
// does not fill the screen gets smaller at the taskbar instead of being cut where Windows may
// round its corners, which it only does for a whole window.
void menuAnimation() {
    BOOL animated=FALSE;
    expect(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animated,0) && animated,
           L"the animations of Windows are off on this machine: those of the menu cannot be seen");
    constexpr unsigned colour=0x206080;
    auto layout=fixture();
    layout.style.wallpaper=false; // A plain colour: the colour of every empty point of the menu is known.
    layout.style.tint=colour;
    layout.style.across=Across::Left; // Windows 11 moves the Start button, and the menu with it, when an application starts or ends.
    Menu menu(&layout);
    menu.show();
    RECT work{};
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    expect(SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0) && GetMonitorInfoW(MonitorFromRect(&work,MONITOR_DEFAULTTOPRIMARY),&screen),
           L"Windows does not say where the taskbar is");
    RECT home=work;
    bool shorter=false;
    int line=0; // Windows draws one along the edges of a window that it rounds.
    // A step toward the taskbar: where the work area stops short of the screen.
    const RECT& all=screen.rcMonitor;
    const POINT step=work.bottom<all.bottom?POINT{0,1}:work.top>all.top?POINT{0,-1}:work.left>all.left?POINT{-1,0}:work.right<all.right?POINT{1,0}:POINT{0,1};
    const int travel=MulDiv(40,static_cast<int>(GetDpiForWindow(menu.window)),96);
    // A point of the menu that deep from its edge on that side, far from the tiles: what a slide
    // cuts off and brings back into view is there.
    const auto edge=[&](int depth) {
        return POINT{step.x?(step.x>0?home.right-depth:home.left+depth-1):home.left+(home.right-home.left)*7/10,
                     step.y?(step.y>0?home.bottom-depth:home.top+depth-1):home.top+(home.bottom-home.top)*7/10};
    };
    const auto away=[&](const Glimpse& g) {return (g.window.left-home.left)*step.x+(g.window.top-home.top)*step.y;};
    const auto inPlace=[&](const Glimpse& g) {return EqualRect(&g.window,&home)!=FALSE && !g.cut;};
    const auto check=[&](const std::vector<Glimpse>& seen,Animation kind,bool coming,const wstring& when) {
        int furthest=0,translucent=0,last=-1,passing=0;
        double longest=0;
        wstring ways;
        for (const auto& g:seen) {
            const int way=away(g);
            RECT wanted=home;
            OffsetRect(&wanted,way*step.x,way*step.y);
            if (shorter) IntersectRect(&wanted,&wanted,&work);
            expect(EqualRect(&g.window,&wanted) && way>=0 && way<=travel && !(shorter && g.cut),
                   L"the menu is not on its way to the taskbar "+when+L": "+std::to_wstring(g.window.left)+L","+std::to_wstring(g.window.top)+L","+
                   std::to_wstring(g.window.right)+L","+std::to_wstring(g.window.bottom)+(g.cut?L", cut":L""));
            if (!g.visible) continue; // It is put back in its place once hidden: see the last state.
            // While Windows moves a window or cuts it, another program can find it between two
            // states for a few microseconds. What lasts is what the screen shows: a step of the
            // animation lasts ten milliseconds or more.
            if (way && g.lasted>=2 && !shorter) expect(g.cut && g.seen.left>=work.left && g.seen.top>=work.top && g.seen.right<=work.right && g.seen.bottom<=work.bottom,
                            L"the sliding menu covers the taskbar "+when+L": "+std::to_wstring(way)+L" from its place, "+
                            (g.cut?L"shown down to "+std::to_wstring(g.seen.bottom)+L" and right to "+std::to_wstring(g.seen.right):wstring(L"whole"))+
                            L", opacity "+std::to_wstring(g.alpha)+L", for "+std::to_wstring(g.lasted)+L" ms");
            if (way && !g.cut && !shorter) {
                ++passing;
                longest=std::max(longest,g.lasted);
            }
            if (g.alpha>0 && g.alpha<255) ++translucent;
            if (!g.alpha) continue; // Not to be seen yet, or no more.
            furthest=std::max(furthest,way);
            if (way!=last) ways+=L" "+std::to_wstring(way);
            if (last>=0) expect(coming?way<=last:way>=last,L"the menu goes back and forth "+when);
            last=way;
        }
        if (!seen.back().visible) expect(inPlace(seen.back()),L"the hidden menu is not back in its place "+when);
        say(L"   "+when+L": "+std::to_wstring(seen.size())+L" states seen, "+std::to_wstring(translucent)+L" translucent, "+std::to_wstring(passing)+L" found whole on the way (at most "+std::to_wstring(longest)+L" ms), ways"+ways);
        expect(kind==Animation::Fade?!furthest:furthest>0,kind==Animation::Fade?L"the menu that fades moves "+when:L"the menu does not slide "+when);
        expect(kind==Animation::Slide?!translucent:translucent>0,kind==Animation::Slide?L"the menu that slides is translucent "+when:L"the menu does not fade "+when);
    };
    const auto cycle=[&](Animation kind,const wstring& name) {
        const auto before=menu.settle();
        PostMessageW(menu.window,WM_APP+10,0,0);
        const auto going=watch(menu.window,[](const Glimpse& g) {return !g.visible;},L"the menu goes, "+name);
        check(going,kind,false,L"going, "+name);
        PostMessageW(menu.window,WM_APP+10,0,0);
        const auto coming=watch(menu.window,[&](const Glimpse& g) {return g.visible && g.alpha==255 && inPlace(g);},L"the menu comes, "+name);
        check(coming,kind,true,L"coming, "+name);
        // Nothing draws the menu again once it is in place: what the slide brought into view
        // shows as it was drawn on the way.
        for (const int depth:{1+line,4,travel/4,travel/2,travel-2,travel+8})
            expect(colourShows(edge(depth),colour),L"the menu is not drawn "+std::to_wstring(depth)+L" from its edge once it has come, "+name);
        const auto after=menu.settle();
        expect(EqualRect(&after.menu,&before.menu) && EqualRect(&after.need(A1).r,&before.need(A1).r) && EqualRect(&after.need(B2).r,&before.need(B2).r),
               L"the menu did not come back as it was, "+name);
    };
    // The list is in the order of Animation.
    const auto animate=[&](Animation kind) {
        const HWND settings=openSettings(menu);
        chooseEntry(GetDlgItem(settings,ANIMATION_CTL),static_cast<int>(kind));
        saveSettings(settings);
        until([&] {return menu.saved().style.animation==kind;},L"the animation is saved",8000);
        menu.show();
    };
    cycle(Animation::Fade,L"fade");
    animate(Animation::Slide);
    cycle(Animation::Slide,L"slide");
    animate(Animation::FadeAndSlide);
    cycle(Animation::FadeAndSlide,L"fade and slide");
    const HWND settings=openSettings(menu);
    nextTab(settings);
    tick(settings,FULL_SCREEN,false);
    saveSettings(settings);
    until([&] {return !menu.saved().style.fullScreen;},L"the size is saved",8000);
    menu.show();
    home=menu.settle().menu;
    bool asked=false;
    line=windowsRounds(edge(80),colour,&asked)?1:0;
    shorter=asked && step.x>=0 && step.y>=0;
    cycle(Animation::FadeAndSlide,L"fade and slide, not in full screen");
}
// A menu that does not fill the screen: the settings give it its place, and its free sides and
// corners are pulled with the mouse, up to the whole work area. It keeps its size from one start
// to the next. Its corners are rounded where Windows rounds those of the others.
void menuSize() {
    constexpr unsigned colour=0x206080;
    auto layout=fixture();
    layout.style.wallpaper=false;
    layout.style.tint=colour;
    Menu menu(&layout);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    auto scene=menu.settle();
    expect(EqualRect(&scene.menu,&work)!=FALSE,L"the menu does not fill the work area at first");
    const auto text=[](const RECT& r) {return std::to_wstring(r.left)+L","+std::to_wstring(r.top)+L","+std::to_wstring(r.right)+L","+std::to_wstring(r.bottom);};
    const auto alike=[](const RECT& a,const RECT& b) {
        return std::abs(a.left-b.left)<=2 && std::abs(a.top-b.top)<=2 && std::abs(a.right-b.right)<=2 && std::abs(a.bottom-b.bottom)<=2;
    };
    const bool rounds=windowsRounds({work.left+(work.right-work.left)*7/10,work.bottom-80},colour);
    say(rounds?L"   Windows rounds the corners":L"   Windows leaves the corners square");
    bool full=true;
    const auto cornerDrawn=[&](POINT at) {return colourShows(at,colour)==(full || !rounds);};
    // The window is where the menu says it is, and is drawn up to its edges, except where its
    // settings hide it.
    const auto stands=[&](const RECT& wanted,const wstring& when) {
        RECT now{},window{};
        until([&] {now=menu.scene().menu;return alike(now,wanted);},L"the menu stands at "+text(wanted)+L" "+when,8000);
        const auto drawn=menu.settle();
        now=drawn.menu;
        GetWindowRect(menu.window,&window);
        expect(EqualRect(&now,&window) && alike(now,wanted),L"the window is at "+text(window)+L" "+when);
        RECT hidden{};
        if (const HWND over=dialog(menu,STYLE_TABS)) GetWindowRect(over,&hidden);
        for (const POINT at:{POINT{now.right-14,now.top+4},POINT{now.right-14,now.bottom-4}})
            expect(PtInRect(&hidden,at) || colourShows(at,colour),L"the menu is not drawn at "+std::to_wstring(at.x)+L","+std::to_wstring(at.y)+L" "+when);
        for (const POINT at:{POINT{now.right-1,now.top},POINT{now.right-1,now.bottom-1}})
            until([&] {return PtInRect(&hidden,at) || cornerDrawn(at);},wstring(L"the menu has ")+(full || !rounds?L"square":L"rounded")+L" corners "+when,3000);
        // Tiles only get smaller on a full screen, to show four groups.
        const RECT& tile=drawn.need(A1).r;
        const wstring size=L"a tile is "+std::to_wstring(tile.right-tile.left)+L" wide "+when;
        if (full) say(L"   "+size);
        expect(full || std::abs(tile.right-tile.left-MulDiv(124,static_cast<int>(GetDpiForWindow(menu.window)),96))<=1,size);
        return now;
    };
    const auto pointer=[](POINT at,PCWSTR wanted,const wstring& what) {
        input::move(at);
        until([&] {
            CURSORINFO now{};
            now.cbSize=sizeof(now); // Windows clears it at each call.
            return GetCursorInfo(&now) && now.hCursor==LoadCursorW(nullptr,wanted);
        },L"the pointer shows "+what,5000);
    };
    const auto pull=[](POINT from,SIZE by,bool cancelled=false,const std::function<void()>& during={}) {
        input::Held held;
        input::glide(from);
        Sleep(60);
        held.press();
        input::glide({from.x+by.cx,from.y+by.cy},24);
        if (during) during();
        if (cancelled) input::key(VK_ESCAPE);
        held.release();
    };
    // The page of the layout, and the two lists that only count without the full screen.
    const auto layoutPage=[&] {
        const HWND settings=openSettings(menu);
        nextTab(settings);
        return settings;
    };
    HWND settings=layoutPage();
    const auto usable=[&] {return IsWindowEnabled(GetDlgItem(settings,ACROSS_CTL)) && IsWindowEnabled(GetDlgItem(settings,DOWN_CTL));};
    expect(!usable(),L"the place can be chosen for a menu that fills the screen");
    tick(settings,FULL_SCREEN,false);
    full=false;
    until(usable,L"the place can be chosen",5000);
    scene=menu.settle();
    RECT now=scene.menu;
    const LONG left=scene.buttonKnown?scene.button.left:work.left;
    say(L"   Start button "+(scene.buttonKnown?text(scene.button):wstring(L"not found"))+L", menu "+text(now));
    expect(now.right-now.left<work.right-work.left && now.bottom-now.top<work.bottom-work.top,L"the menu still fills the work area");
    stands({left,now.top,now.right,work.bottom},L"at first");
    saveSettings(settings);
    until([&] {return !menu.saved().style.fullScreen;},L"the setting is saved",8000);
    // Held by the Start button and by the taskbar: the two other sides are free.
    pointer({now.right-3,(now.top+now.bottom)/2},IDC_SIZEWE,L"that the right side can be pulled");
    pointer({(now.left+now.right)/2,now.top+2},IDC_SIZENS,L"that the top can be pulled");
    pointer({now.right-3,now.top+2},IDC_SIZENESW,L"that the corner can be pulled");
    pointer({(now.left+now.right)/2,now.bottom-3},IDC_ARROW,L"that the bottom is held");
    pointer({now.left+2,now.top+150},IDC_ARROW,L"that the left side is held");
    const POINT corner{now.right-3,now.top+2};
    pull(corner,{-90,70},true);
    now=stands(now,L"once Escape has cancelled");
    expect(!menu.saved().menuWidth && !menu.saved().menuHeight,L"a cancelled size was saved");
    // What stands in for the menu meanwhile looks the same, and nothing shows where the menu was.
    pull(corner,{-90,70},false,[&] {
        const POINT at{now.right-91,now.top+70};
        until([&] {return colourShows({at.x-13,at.y+4},colour) && cornerDrawn(at) && !colourShows({now.right-14,now.top+4},colour);},L"the corner that is pulled is drawn",3000);
    });
    now=stands({now.left,now.top+70,now.right-90,now.bottom},L"once its corner is pulled");
    const int dpi=static_cast<int>(GetDpiForWindow(menu.window));
    const auto kept=[&] {const auto saved=menu.saved();return std::abs(MulDiv(saved.menuWidth,dpi,96)-(now.right-now.left))<=2 && std::abs(MulDiv(saved.menuHeight,dpi,96)-(now.bottom-now.top))<=2;};
    until(kept,L"the size is saved",8000);
    scene=menu.settle();
    for (const auto& tile:scene.tiles) expect(tile.r.left>=now.left,L"tile "+tile.id+L" is outside the menu");
    menu.restart();
    now=stands(now,L"after a restart");
    // Past the corner of the screen: it fills all that it can, and is still not a full screen menu.
    pull({now.right-3,now.top+2},{work.right+2-now.right,work.top-2-now.top});
    now=stands({left,work.top,work.right,work.bottom},L"once pulled to the corner");
    expect(!menu.saved().style.fullScreen,L"a menu pulled to the corner became a full screen menu");
    pull({now.right-1,(now.top+now.bottom)/2},{-150,0});
    now=stands({now.left,now.top,now.right-150,now.bottom},L"once its right side is pulled back");
    pull({(now.left+now.right)/2,now.top},{0,120});
    now=stands({now.left,now.top+120,now.right,now.bottom},L"once its top is pulled back");
    // The other places, followed while they are chosen.
    settings=layoutPage();
    const LONG wide=now.right-now.left,high=now.bottom-now.top;
    chooseEntry(GetDlgItem(settings,ACROSS_CTL),static_cast<int>(Across::Right));
    stands({work.right-wide,work.bottom-high,work.right,work.bottom},L"on the right");
    chooseEntry(GetDlgItem(settings,DOWN_CTL),static_cast<int>(Down::Top));
    stands({work.right-wide,work.top,work.right,work.top+high},L"at the top");
    chooseEntry(GetDlgItem(settings,ACROSS_CTL),static_cast<int>(Across::Left));
    stands({work.left,work.top,work.left+wide,work.top+high},L"on the left");
    chooseEntry(GetDlgItem(settings,ACROSS_CTL),static_cast<int>(Across::Center));
    chooseEntry(GetDlgItem(settings,DOWN_CTL),static_cast<int>(Down::Center));
    const LONG x=(work.left+work.right-wide)/2,y=(work.top+work.bottom-high)/2;
    stands({x,y,x+wide,y+high},L"in the centre");
    expect(IsWindowVisible(settings) && GetForegroundWindow()==settings,L"the menu came before its settings");
    saveSettings(settings);
    until([&] {const auto style=menu.saved().style;return style.across==Across::Center && style.down==Down::Center;},L"the place is saved",8000);
    // Both sides of a centred menu move alike.
    pull({x+wide-3,y+2},{-40,30});
    now=stands({x+40,y+30,x+wide-40,y+high-30},L"once a corner of the centred menu is pulled");
    pull({now.right-3,now.top+2},{work.right+2-now.right,work.top-2-now.top});
    now=stands(work,L"once the centred menu is pulled to the corner");
    // Hidden and shown again, then full screen again: its size is kept for later.
    menu.front();
    input::key(VK_ESCAPE);
    until([&] {return !menu.scene().visible;},L"Escape hides the menu",8000);
    menu.show();
    stands(now,L"once shown again");
    settings=layoutPage();
    tick(settings,FULL_SCREEN,true);
    full=true;
    stands(work,L"in full screen again");
    saveSettings(settings);
    until([&] {return menu.saved().style.fullScreen;},L"the full screen is saved",8000);
    expect(kept(),L"the size was lost");
}
struct Case {const wchar_t* name;void (*run)();};
const Case cases[]={
    {L"first-launch",firstLaunch},{L"fixture",fixtureShown},{L"reorder",reorderInGroup},{L"move-to-group",moveToGroup},
    {L"empty-place",emptyPlace},{L"folder",folder},{L"remove",removeTile},{L"search",search},{L"search-launch",searchLaunch},{L"typed-path",openTypedPath},
    {L"launch",launchApplication},{L"settings",settingsTabs},{L"settings-effects",settingsEffects},{L"notifications",tileNotifications},{L"player",playerTile},{L"background",backgroundFollows},{L"background-blur",backgroundBlur},{L"menu-animation",menuAnimation},{L"menu-size",menuSize},{L"dialog-texts",dialogTexts},{L"widget-window",widgetWindow},
    {L"wheel",wheelScroll},{L"scrolling",scrolling},{L"drag-past-screen",dragPastTheScreen},{L"tile-editor",tileEditor},
    {L"tile-size",tileSize},{L"tile-size-move",moveSizedTile},{L"tile-size-folder",sizeInFolder},
    {L"icon-picker",iconPicker},{L"reading-keeps-extensions",readingKeepsExtensions},{L"group-rename",renameGroup},{L"group-new",newGroup},{L"group-move",moveGroup},
    {L"applications",applicationsList},{L"restart",restartKeepsLayout},{L"second-start",secondStart},{L"unreadable-layout",unreadableLayout},
};
}

int wmain(int argc,wchar_t** argv) {
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr,self,ARRAYSIZE(self));
    application=fs::path(self).parent_path()/L"TileinStart.exe";
    results=fs::path(self).parent_path()/L"ui-results";
    std::vector<wstring> only;
    for (int i=1;i<argc;++i) {
        const wstring option=argv[i];
        if (option==L"--idle") return 0; // Started from the tile of the player: see StartMenuShortcut.
        if (option==L"--app" && i+1<argc) application=argv[++i];
        else if (option==L"--out" && i+1<argc) results=argv[++i];
        else if (option==L"--case" && i+1<argc) only.push_back(argv[++i]);
    }
    std::error_code ignored;
    fs::create_directories(results,ignored);
    for (const auto name:{L"journal.txt",L"results.tsv",L"summary.txt"}) fs::remove(results/name,ignored);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int failed=0,passed=0;
    try {
        if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) fail(L"Windows Runtime is not available");
        ULONG_PTR token=0;
        Gdiplus::GdiplusStartupInput graphics;
        Gdiplus::GdiplusStartup(&token,&graphics,nullptr);
        expect(fs::exists(application),L"missing "+application.wstring());
        expect(running(L"TileinStart.exe").empty(),L"Tile in Start is already running in this session: it is left alone");
        HDESK desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
        expect(desktop!=nullptr,L"no input desktop: the session is locked or not interactive");
        CloseDesktop(desktop);
        for (const auto& test:cases) {
            const bool chosen=only.empty() || std::find(only.begin(),only.end(),test.name)!=only.end();
            // The first case also learns the pins of this Windows, which every prepared layout needs.
            if (!chosen && test.run!=firstLaunch) continue;
            const auto start=GetTickCount64();
            wstring verdict=L"PASS",reason;
            pictured=current=test.name;
            stopped=0;
            try {test.run();}
            catch (const Failure& failure) {verdict=L"FAIL";reason=failure.reason;}
            catch (const std::exception& error) {verdict=L"FAIL";reason=L"exception: "+wstring(error.what(),error.what()+strlen(error.what()));}
            // Whatever the case checked, a menu that stopped on an error is a failure.
            if (stopped) {
                if (verdict==L"FAIL") reason+=L"; ";
                reason+=L"the menu stopped on an error: its report is with the results";
                verdict=L"FAIL";
            }
            if (verdict==L"FAIL") {
                ++failed;
                if (!pictured.empty()) screenshot(results/(wstring(test.name)+L".png"));
                // Whatever the failure left open: a popup menu, a held key.
                input::key(VK_ESCAPE);
            } else ++passed;
            pictured.clear();
            wstring line=verdict;
            line+=L'\t';
            line+=test.name;
            line+=L'\t';
            line+=std::to_wstring(GetTickCount64()-start);
            line+=L'\t';
            line+=reason;
            append(results/L"results.tsv",line+L"\n");
            say(line);
            if (verdict==L"FAIL" && test.run==firstLaunch) break;
        }
    } catch (const Failure& failure) {
        ++failed;
        say(L"FAIL\tbench\t0\t"+failure.reason);
        append(results/L"results.tsv",L"FAIL\tbench\t0\t"+failure.reason+L"\n");
    }
    wstring summary=failed?L"FAIL ":L"PASS ";
    summary+=std::to_wstring(passed);
    summary+=L" passed, ";
    summary+=std::to_wstring(failed);
    summary+=L" failed\n";
    append(results/L"summary.txt",summary);
    return failed;
}
