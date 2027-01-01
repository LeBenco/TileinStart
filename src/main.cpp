#include "reorder.h"
#include "folder.h"
#include "program_search.h"
#include "program_tree.h"
#include <roapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include "sidebar_menu.h"
#include "language.h"
#include "update.h"
#include "notifications.h"
#include "players.h"
#include "signin.h"
#include "crash.h"
#include <wrl/client.h>
#include <appmodel.h>
#include <commctrl.h>
#include <atomic>
#include <dwmapi.h>
#include <shlwapi.h>
#include <map>
#include <fstream>
#include <chrono>
#include <cmath>
#include <utility>
#include <optional>
#include <tuple>

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace tis {
using namespace Gdiplus;
using std::to_wstring;
using Clock=std::chrono::steady_clock;
const auto started=Clock::now();
static fs::path directory;
static bool diagnostic;
static double millis(Clock::time_point t) {
    return std::chrono::duration<double,std::milli>(Clock::now()-t).count();
}
static double sinceCreation() {
    FILETIME creation{},exitTime{},kernel{},user{},now{};
    GetProcessTimes(GetCurrentProcess(),&creation,&exitTime,&kernel,&user);
    GetSystemTimePreciseAsFileTime(&now);
    auto ticks=[](FILETIME f) {return (static_cast<ULONGLONG>(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
    return static_cast<double>(ticks(now)-ticks(creation))/10000;
}
void trace(const wstring& line) {
    note(line); // Always kept in memory, for a crash report.
    if (!diagnostic) return;
    std::ofstream out(directory/L"timing.tsv",std::ios::app);
    auto s=to_wstring(millis(started))+L"\t"+line+L"\n";
    std::string buf(s.size()*4,0);
    int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),buf.data(),(int)buf.size(),nullptr,nullptr);
    out.write(buf.data(),n);
}

namespace {
constexpr wchar_t windowClass[]=L"TileinStart.Menu";
constexpr UINT applyAsync=WM_APP+20,openSettings=WM_APP+25;
UINT taskbarCreated;
HWND hwnd;
HWND settings;
bool customStart=false;
ULONGLONG pendingStart=0;
bool lab=false;
Layout layout;
// A pin refresh can save the layout while the modeless dialog is open.
// Only rendering uses the unsaved style.
std::optional<Appearance> draftStyle;
const Appearance& currentStyle() {return draftStyle?*draftStyle:layout.style;}
fs::path storeFile;
vector<App> catalog;
HANDLE cancel;
std::thread syncThread, iconThread, settingsThread;
// The pins are read by one thread, which keeps its COM apartment as long as the program runs.
// A thread for each reading left COM when it had finished: Windows then unloaded the Shell
// extensions the reading had brought in, while a context menu could still be running their code.
enum class Reading : std::uint8_t { Idle, Asked, Done };
std::atomic<Reading> reading{Reading::Idle};
HANDLE readingWanted=nullptr;
constexpr UINT launched=WM_APP+22;
struct Activation { std::thread worker; wstring name; bool ok=false; };
std::map<UINT_PTR,Activation> activations;
Snapshot snapshot;
int readings=0; // Readings of the pins that have ended, for the map that the tests read.
using programs::Search;
std::unique_ptr<Search> finder;
using programs::Tree;
std::unique_ptr<Tree> drawer;
constexpr UINT programsReady=WM_APP+23,queryEmptied=WM_APP+24;
std::shared_ptr<const ProgramCatalog> installed;

// Only immutable names, IDs and paths cross from the Shell apartment.
void publishCatalog(std::shared_ptr<const ProgramCatalog> apps) {
    // Keep the existing tree intact while a refresh is still resolving paths.
    if (!apps->complete && std::atomic_load(&installed)) return;
    std::atomic_store(&installed,std::move(apps));
    PostMessageW(hwnd,programsReady,0,0);
}
using Images=std::map<wstring,Picture>;
Images images,decoded;
Images miniatures; // Folder contents, keyed by the icons they show.
// Keep one neutral frame while hidden. Hover, keyboard focus and dragging are transient.
HBITMAP cached{};

// Keep a pre-scaled wallpaper only while the menu is visible. During motion
// the front buffer is just the damaged rectangle, in physical pixels.
struct Surface {
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ previous;
    Surface(HDC screen,int w,int h,HBITMAP reuse=nullptr)
        : dc(CreateCompatibleDC(screen)),bitmap(reuse?reuse:CreateCompatibleBitmap(screen,w,h)),
          previous(dc && bitmap?SelectObject(dc,bitmap):nullptr) {}
    Surface(const Surface&)=delete;
    Surface& operator=(const Surface&)=delete;
    ~Surface() {
        if (previous) SelectObject(dc,previous);
        if (dc) DeleteDC(dc);
        if (bitmap) DeleteObject(bitmap);
    }
    HBITMAP release() {return std::exchange(bitmap,nullptr);}
};
std::unique_ptr<Surface> backdrop;
float cacheOffset=-1,cacheSideways=-1,cacheWidth=0,cacheHeight=0,cacheDpi=0;
TextRenderingHint cacheText=TextRenderingHintSystemDefault;
void forgetFrame() {
    if (cached) DeleteObject(cached);
    cached=nullptr;
}
bool again=false,applying=false,busy=false,buttonOK=false,keyboardOK=true,dragging=false,waiting=false;
wstring failure;
float dpi=1,width=0,height=0,offset=0,limit=0;
float sideways=0,reach=0; // The same sideways: how far the board is scrolled to the left, and how far it can be.
RECT workArea{}; // The screen without its taskbar, once the menu has been given its place.
RECT menuHome{}; // Where the menu stands once open: the work area, or a part of it.
constexpr float head=12,foot=8,margin=86;
constexpr float rail=58; // The side bar. A board scrolled sideways does not show under it.
enum Kind { Nothing, TileHit, Heading, Applications, Refresh, Style, WindowsSettings, Account, Power, Docs, Photos };
std::thread wallpaperThread;
// The picture behind the menu as it was read, and as it is drawn: blurred when the settings ask.
Picture sharp,wallpaper,nextWallpaper;
constexpr UINT wallpaperReady=WM_APP+21;
bool reloadWallpaper=false;
struct Hit {
    Kind kind=Nothing;
    int group=-1,index=-1;
    RectF rect{};
    int child=-1; // Tile inside the open folder at group and index.
    players::Button button=players::Button::None; // Of a player, on its tile. The tile is the same whatever the button.
    bool operator==(const Hit& other) const {
        return kind==other.kind && group==other.group && index==other.index && child==other.child;
    }
};
Tile& tileOf(const Hit& hit) {
    auto& tile=layout.groups.at(hit.group).tiles.at(hit.index);
    if (hit.child<0) return tile;
    return tile.children.at(hit.child);
}
vector<Hit> hits;
Hit hover,pressed,focus;
PointF down;

// The notifications of the applications, by their identifier, the last one first.
notifications::Reading received;
std::map<wstring,vector<notifications::Message>,Insensitive> messages;
// What the players play, and the same by the identifier of their application.
players::Tracks heard;
std::map<wstring,std::shared_ptr<const players::Track>,Insensitive> tracks;
Notice noticeOf(const Tile& tile) {
    Notice notice;
    notice.color=received.accent;
    // A folder adds up what its tiles show.
    for (const auto& child:tile.children) notice.count+=noticeOf(child).count;
    if (tile.folder()) return notice;
    if (const auto track=tracks.find(tile.app.id);track!=tracks.end() && showsPlaying(currentStyle(),tile)) notice.track=track->second;
    const int mode=notificationMode(currentStyle(),tile);
    if (mode==NoNotifications) return notice;
    const auto found=messages.find(tile.app.id);
    if (found==messages.end()) return notice;
    const auto& all=found->second;
    notice.count=static_cast<int>(all.size());
    if (mode==ReadNotifications) notice.latest.assign(all.begin(),all.begin()+std::min(3,notice.count));
    return notice;
}

// Only the tile under the pointer is registered. Common Controls handles
// the user's hover delay, placement and automatic dismissal.
struct TileTip {
    HWND window{};
    TOOLINFOW tool{};
    wstring name;

    // The name when the tile does not show it, or else what it plays and its notifications: how
    // many, then the last ones, whatever the size of the tile.
    static wstring text(const Appearance& style,const Tile& tile,const Notice& notice={}) {
        if (!notice.count && !notice.track && !tile.widget() && showsLabel(style,tile)) return {};
        wstring lines=tile.folder()?tile.title:tile.app.name;
        if (notice.count) {
            if (!lines.empty()) lines+=L", ";
            lines+=notice.count==1?tr(L"1 notification"):tr(L"{0} notifications",to_wstring(notice.count));
        }
        const auto add=[&](wstring line,const wstring& more) {
            if (!line.empty() && !more.empty()) line+=L" – ";
            line+=more;
            if (line.empty()) return;
            constexpr size_t longest=160;
            if (line.size()>longest) line=line.substr(0,longest-1)+L"…";
            lines+=L"\n"+line;
        };
        if (notice.track) add(notice.track->title,notice.track->artist);
        for (const auto& message:notice.latest) add(message.title,message.body);
        return lines;
    }
    void clear() {
        if (name.empty()) return;
        SendMessageW(window,TTM_POP,0,0);
        SendMessageW(window,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&tool));
        name.clear();
    }
    // What the tile says can change under a pointer that stays still.
    void refresh() {
        if (name.empty()) return;
        auto caption=hover.kind==TileHit?text(currentStyle(),tileOf(hover),noticeOf(tileOf(hover))):wstring();
        if (caption.empty()) return clear();
        if (caption==name) return;
        name=std::move(caption);
        tool.lpszText=name.data();
        SendMessageW(window,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tool));
    }
    void track(const Hit& hit,MSG msg) {
        if (!(hover==hit)) clear();
        if (hit.kind!=TileHit) return;
        if (name.empty()) {
            const auto notice=noticeOf(tileOf(hit));
            auto caption=text(currentStyle(),tileOf(hit),notice);
            if (caption.empty()) return;
            if (!window) {
                window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
                    WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
                    hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
                if (!window) return;
            }
            // Messages take several lines, and longer to read.
            SendMessageW(window,TTM_SETMAXTIPWIDTH,0,std::lround(420*dpi));
            SendMessageW(window,TTM_SETDELAYTIME,TTDT_AUTOPOP,notice.latest.empty()?LPARAM{-1}:MAKELPARAM(20000,0));
            const auto& r=hit.rect;
            name=std::move(caption);
            tool.cbSize=sizeof(tool);
            tool.hwnd=hwnd;
            tool.uId=1;
            tool.uFlags=TTF_TRANSPARENT;
            tool.rect={static_cast<LONG>(r.X*dpi),static_cast<LONG>(r.Y*dpi),
                       static_cast<LONG>(std::ceil(r.GetRight()*dpi)),static_cast<LONG>(std::ceil(r.GetBottom()*dpi))};
            tool.lpszText=name.data();
            if (!SendMessageW(window,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool))) {
                name.clear();
                return;
            }
        }
        msg.time=static_cast<DWORD>(GetMessageTime());
        GetCursorPos(&msg.pt);
        SendMessageW(window,TTM_RELAYEVENT,0,reinterpret_cast<LPARAM>(&msg));
    }
};
TileTip tileTip;
int tileCount() {
    int count=0;
    for (auto& g : layout.groups) count+=(int)g.tiles.size();
    return count;
}
wstring key(const Tile& t) {return t.app.id+L"\n"+t.image+(t.imageIndex?L","+to_wstring(t.imageIndex):wstring())+(iconTrim(currentStyle(),t)?L"\n\x1":L"");}
void redraw() { InvalidateRect(hwnd,nullptr,FALSE); }
// The file the background comes from, and its state: the image chosen in the settings, or
// the wallpaper of Windows. A change of the file, of its date or of its size is another picture.
struct Source {
    wstring path;
    FILETIME written{};
    ULONGLONG size=0;
    bool operator==(const Source& other) const {
        return same(path,other.path) && CompareFileTime(&written,&other.written)==0 && size==other.size;
    }
};
Source wallpaperSource() {
    Source source;
    source.path=currentStyle().image;
    if (source.path.empty()) {
        wchar_t file[32768]{};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER,ARRAYSIZE(file),file,0)) source.path=file;
    }
    if (source.path.empty())
        source.path=expanded(L"%APPDATA%\\Microsoft\\Windows\\Themes\\TranscodedWallpaper");
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(source.path.c_str(),GetFileExInfoStandard,&data)) {
        source.written=data.ftLastWriteTime;
        source.size=(static_cast<ULONGLONG>(data.nFileSizeHigh)<<32u)|data.nFileSizeLow;
    }
    return source;
}
Source backgroundSource; // What the background was last read from.
void backgroundImage() {
    backdrop.reset();
    wallpaper.reset();
    sharp.reset();
    forgetFrame();
    backgroundSource={};
    if (wallpaperThread.joinable()) {reloadWallpaper=true;return;}
    if (!currentStyle().wallpaper) return;
    backgroundSource=wallpaperSource();
    wallpaperThread=std::thread([path=backgroundSource.path]{
        Tile t;
        t.image=path;
        try {nextWallpaper=picture(t);} catch (...) {nextWallpaper.reset();}
        PostMessageW(hwnd,wallpaperReady,0,0);
    });
}
void arrangeHits();
// Reads the background again when it no longer comes from what was read. Asked when the menu
// opens and when Windows says that the desktop changed: one call to Windows and one look at a file.
void followWallpaper() {
    if (currentStyle().wallpaper && !(wallpaperSource()==backgroundSource)) backgroundImage();
}
// Windows broadcasts a change of wallpaper only when the program that makes it asks for that.
// The settings of the desktop are in the registry whoever changes them: Windows is asked to say
// when they change. It says so once: the main thread, which lasts as long as the program, asks
// again each time. Nothing is looked at in between.
constexpr UINT desktopChanged=WM_APP+26,updateChanged=WM_APP+27,updateNotice=WM_APP+28,notificationsRead=WM_APP+29,widgetsRead=WM_APP+30,playersRead=WM_APP+31;
HKEY desktopKey=nullptr;
HANDLE desktopEvent=nullptr,desktopWait=nullptr;
void CALLBACK desktopSignal(void*,BOOLEAN) {PostMessageW(hwnd,desktopChanged,0,0);}
void awaitDesktopChange() {
    if (desktopKey) RegNotifyChangeKeyValue(desktopKey,FALSE,REG_NOTIFY_CHANGE_LAST_SET,desktopEvent,TRUE);
}
void watchDesktop() {
    if (RegOpenKeyExW(HKEY_CURRENT_USER,L"Control Panel\\Desktop",0,KEY_NOTIFY,&desktopKey)!=ERROR_SUCCESS) {desktopKey=nullptr;return;}
    desktopEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if (!desktopEvent || !RegisterWaitForSingleObject(&desktopWait,desktopEvent,desktopSignal,nullptr,INFINITE,WT_EXECUTEDEFAULT)) {
        RegCloseKey(desktopKey);
        desktopKey=nullptr;
        return;
    }
    awaitDesktopChange();
}
void unwatchDesktop() {
    // The wait first, and until a signal under way has ended: closing the key signals the event.
    if (desktopWait) UnregisterWaitEx(desktopWait,INVALID_HANDLE_VALUE);
    if (desktopKey) RegCloseKey(desktopKey);
    if (desktopEvent) CloseHandle(desktopEvent);
    desktopWait=desktopEvent=nullptr;
    desktopKey=nullptr;
}
void save() {
    trace(L"save");
    tileTip.clear();
    miniatures.clear();
    forgetFrame();
    // The hit list describes the layout that just changed. A mouse message can come before
    // the next paint rebuilds it, and must not find a tile that is gone.
    arrangeHits();
    try { layout.save(storeFile); }
    catch (...) {
        MessageBoxW(hwnd,tr(L"Unable to write layout.json. Your changes are kept in memory only."),L"Tile in Start",MB_ICONWARNING);
    }
}
void icons() {
    if (iconThread.joinable()) return;
    vector<Tile> missing;
    std::set<wstring> wanted;
    auto need=[&](const Tile& tile) {
        const auto id=key(tile);
        if (wanted.insert(id).second && !images.count(id)) missing.push_back(tile);
    };
    if (finder) {
        for (int i=finder->first;i<finder->end();++i) {
            Tile tile;
            tile.app=finder->rows[i];
            need(tile);
        }
    } else if (drawer && !drawer->index) {
        for (int i=drawer->first;i<drawer->end();++i) {
            const auto& app=drawer->rows[i].app;
            if (!app.id.empty()) need(Tile{app,{},{}});
        }
    }
    for (const auto& group:layout.groups) for (const auto& tile:group.tiles) {
        if (!showsContents(tile) && !tile.full) need(tile);
        for (const auto& child:tile.children) need(child);
    }
    for (auto it=images.begin();it!=images.end();)
        if (!wanted.count(it->first)) it=images.erase(it); else ++it;
    if (missing.empty()) return;
    iconThread=std::thread([pending=std::move(missing)]{
        auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        for (auto& tile : pending) {
            if (WaitForSingleObject(cancel,0)==WAIT_OBJECT_0) break;
            auto id=key(tile);
            try { decoded[id]=picture(tile,iconTrim(currentStyle(),tile)); } catch (...) { decoded[id]={}; }
        }
        if (SUCCEEDED(hr)) CoUninitialize();
        PostMessageW(hwnd,iconsReady,0,0);
    });
}
void requestSync() {
    if (reading!=Reading::Idle || waiting) { again=true; return; }
    reading=Reading::Asked;
    if (!syncThread.joinable()) syncThread=std::thread([]{
        const auto hr=RoInitialize(RO_INIT_SINGLETHREADED);
        HANDLE wake[]={cancel,readingWanted};
        for (;;) {
            // Between two readings the apartment still serves what the Shell left in it.
            DWORD which=0;
            const bool asked=SUCCEEDED(hr)?
                CoWaitForMultipleHandles(static_cast<DWORD>(COWAIT_DISPATCH_CALLS)|static_cast<DWORD>(COWAIT_DISPATCH_WINDOW_MESSAGES),INFINITE,
                                         ARRAYSIZE(wake),wake,&which)==S_OK && which==1:
                WaitForMultipleObjects(ARRAYSIZE(wake),wake,FALSE,INFINITE)==WAIT_OBJECT_0+1;
            if (!asked) break;
            try {snapshot=refresh(cancel,publishCatalog);}
            catch (...) { snapshot={}; snapshot.error=N_(L"Unable to read the pins"); }
            reading=Reading::Done; // The main thread takes the result once it has seen this.
            PostMessageW(hwnd,sourceReady,0,0);
        }
        if (SUCCEEDED(hr)) RoUninitialize();
    });
    SetEvent(readingWanted);
    if (!layout.initialized) redraw();
}
constexpr UINT_PTR frameTimer=2,scrollTimer=1,fadeTimer=3,folderTimer=4;
reorder::Board boardOf(const vector<Group>& groups) {
    const auto& style=currentStyle();
    return reorder::Board::fitted(groups,style.columns,{width,height},-1,{style.scrollVertical,style.scrollHorizontal},!style.fullScreen);
}
constexpr double glideMs=170;
struct Gesture {
    reorder::Board original=boardOf(layout.groups);
    reorder::Positions from{layout.groups,original},to=from;
    reorder::Target target;
    Layout draft;
    PointF pointer{};
    Clock::time_point changed{};
    bool valid=false,ticking=false;
    Images sprites;
    Picture hoveredTile;
    int settlingGroup=-1;

    float progress() const {
        return std::min(1.f,static_cast<float>(millis(changed)/glideMs));
    }
    void animate() {
        changed=Clock::now();
        // Re-target without postponing the next frame on every mouse move.
        if (!ticking) ticking=SetTimer(hwnd,frameTimer,USER_TIMER_MINIMUM,nullptr)!=0;
        if (!ticking) changed={};
    }
    // The press point is fixed in the viewport. Only the board below it scrolls.
    RectF floating(int index) const {
        auto r=pressed.rect;
        r.X+=pointer.X-down.X+sideways;
        r.Y+=pointer.Y-down.Y+offset;
        if (pressed.kind==Heading) {
            const auto& anchor=original.blocks[pressed.group].bounds;
            r.Height=anchor.Height;
            if (index>=0) {
                auto tile=original.tile(pressed.group,index);
                tile.Offset(r.X-anchor.X,r.Y-anchor.Y);
                return tile;
            }
        }
        return r;
    }
    const Group* proposedGroup() const {
        if (valid && target.createGroup) {
            // Moving the last tile may also remove a group before the insertion.
            const auto it=std::find_if(draft.groups.begin(),draft.groups.end(),
                [this](const Group& group) {return !from.headings.count(group.name);});
            if (it!=draft.groups.end()) return &*it;
        }
        return nullptr;
    }
    void commitDraft() {
        // The extra heading exists only in the projection until mouse-up.
        // Include it in both position maps before animating the live layout.
        if (const auto* created=proposedGroup())
            from.headings.emplace(created->name,to.lookup(*created,-1));
        layout.groups.swap(draft.groups);
    }
    // The folder takes over the place of the tile that received the drop.
    void landInFolder() {
        const auto* folder=draft.holder(layout.groups[pressed.group].tiles[pressed.index].app.id);
        if (!folder) return;
        const auto place=from.lookup(layout.groups[target.destination],target.onto);
        from.tiles[folder->app.id]=place;
        sprites.erase(folder->app.id);
        to=reorder::Positions(draft.groups,boardOf(draft.groups));
    }
    void startDrop(const Group& group) {
        from.lookup(group,pressed.index)=floating(pressed.index);
        if (pressed.kind==Heading) {
            for (int i=0;i<static_cast<int>(group.tiles.size());++i)
                from.lookup(group,i)=floating(i);
        }
    }
};
std::unique_ptr<Gesture> gesture;
// Layout before a tile left its folder. Restored unless the drop is accepted.
std::optional<vector<Group>> beforeTaking;

void refreshFolder();
// The stored name of a group of the menu, or of a folder. Null past the last one.
wstring* groupName(const wstring& folder,int group) {
    const auto i=static_cast<size_t>(group);
    if (folder.empty()) return i<layout.groups.size()?&layout.groups[i].name:nullptr;
    auto* tile=layout.find(folder);
    return tile && i<tile->sections.size()?&tile->sections[i].name:nullptr;
}
struct TitleEdit : TextField {
    int group=-1;
    wstring folder{}; // Empty for the menu itself.
    bool invalid=false;
    wstring value() const {
        auto name=text();
        name.erase(0,name.find_first_not_of(L" \t"));
        name.erase(name.find_last_not_of(L" \t")+1);
        return name;
    }
    bool accepts(const wstring& name) const {
        if (name.empty()) return true; // Any number of groups can go without a title.
        // A default name counts as taken in French and as displayed.
        for (int i=0;const auto* other=groupName(folder,i);++i)
            if (i!=group && (same(*other,name) || same(groupTitle(*other),name))) return false;
        return true;
    }
    // What the group is called when it is left without a title.
    wstring unseen() const {
        wstring name=noTitle;
        const auto taken=[&] {
            for (int i=0;const auto* other=groupName(folder,i);++i) if (same(*other,name)) return true;
            return false;
        };
        for (int n=2;taken();++n) name=noTitle+(L" "+to_wstring(n));
        return name;
    }
};
std::unique_ptr<TitleEdit> editing;
enum class EndEdit : std::uint8_t { Accept, Cancel, Blur };

void finishTitle(EndEdit how) {
    if (!editing) return;
    auto name=editing->value();
    const bool valid=editing->accepts(name);
    if (!valid && how==EndEdit::Accept) {
        SendMessageW(editing->field,EM_SETSEL,0,-1);
        return;
    }
    const auto folder=editing->folder;
    auto* stored=groupName(folder,editing->group);
    const bool changed=stored && how!=EndEdit::Cancel && valid && name!=groupTitle(*stored);
    if (changed && name.empty()) name=editing->unseen();
    if (GetActiveWindow()==hwnd && GetFocus()==editing->field) SetFocus(hwnd);
    editing.reset();
    if (changed) {
        *stored=std::move(name);
        if (!folder.empty()) layout.find(folder)->tidy();
        save();
        refreshFolder();
    }
    redraw();
    PostMessageW(hwnd,applyAsync,0,0);
}

// Intercept these keys before TranslateMessage can queue a second WM_CHAR.
bool titleKey(WPARAM vk) {
    if (!editing) return false;
    if (vk==VK_ESCAPE) finishTitle(EndEdit::Cancel);
    else if (vk==VK_RETURN || vk==VK_TAB) finishTitle(EndEdit::Accept);
    else return false;
    return true;
}

void apply() {
    if (!waiting || busy || editing || pressed.kind!=Nothing || gesture || applying) return;
    applying=true;
    waiting=false;
    if (failure!=snapshot.error) forgetFrame();
    failure=snapshot.error;
    if (!snapshot.catalog.empty()) catalog=std::move(snapshot.catalog);
    if (failure.empty()) {
        if (!snapshot.startGroups.empty() && std::none_of(layout.groups.begin(),layout.groups.end(),
                [](const Group& group){return !group.tiles.empty();})) {
            layout.adopt(snapshot.startGroups);
            layout.initialized=true;
            save();
        } else if (layout.sync(snapshot.pinned,&snapshot.knownUnpinned)) save();
        icons();
    }
    trace(wstring(snapshot.exported?L"layout-pins\t":L"shell-pins\t")+to_wstring(snapshot.knownUnpinned.size()));
    trace(L"export\t"+to_wstring(snapshot.elapsed)+L"\t"+to_wstring(snapshot.pinned.size())+L"\t"+
          to_wstring(catalog.size())+L"\t"+failure);
    snapshot={};
    applying=false;
    if (again) {again=false;requestSync();}
    redraw();
}
void arrangeHits() {
    hits.clear();
    hits.push_back({Applications,-1,-1,{0,4,50,48}});
    hits.push_back({Refresh,-1,-1,{0,52,50,48}});
    const auto board=boardOf(layout.groups);
    for (int i=0;i<static_cast<int>(board.blocks.size());++i) {
        const auto& b=board.blocks[i];
        hits.push_back({Heading,i,-1,{b.bounds.X,b.bounds.Y,b.bounds.Width,50}});
        for (int j=0;j<b.count;++j) hits.push_back({TileHit,i,j,board.tile(i,j)});
    }
    // From the bottom, those that a low menu has room for under the two at the top.
    float up=288;
    for (const auto kind:{Docs,Photos,Style,WindowsSettings,Account,Power}) {
        if (height-up>=100) hits.push_back({kind,-1,-1,{0,height-up,50,48}});
        up-=48;
    }
    // A gap near the bottom must not extend the scroll range on every frame.
    limit=board.limit;
    offset=std::clamp(offset,0.f,limit);
    // While something is dragged, one more column can be reached, to drop it there.
    reach=board.reach+(dragging && board.scroll.horizontal?board.pitch:0.f);
    sideways=std::clamp(sideways,0.f,reach);
    for (auto& hit : hits) if (hit.group>=0) hit.rect.Offset(-sideways,-offset);
}
void editTitle(const wstring& folder,int group,const RectF& r) {
    const auto* name=groupName(folder,group);
    auto editor=std::make_unique<TitleEdit>();
    editor->group=group;
    editor->folder=folder;
    if (!name || !editor->create(hwnd,groupTitle(*name).c_str(),dpi,
                                 {r.X+6,r.Y+4,r.Width-12,23},{15,80})) return;
    hover=focus={};
    editing=std::move(editor);
    redraw();
    ShowWindow(editing->field,SW_SHOW);
    SetFocus(editing->field);
    SendMessageW(editing->field,EM_SETSEL,0,-1);
}
void beginTitle(const Hit& hit) {
    if (editing || hit.kind!=Heading) return;
    if (hit.child>=0) {
        editTitle(tileOf({TileHit,hit.group,hit.index}).app.id,hit.child,hit.rect);
        return;
    }
    auto it=std::find(hits.begin(),hits.end(),hit);
    if (it==hits.end()) return;
    auto r=it->rect;
    // Keep a partially scrolled heading and its editor together.
    const auto top=std::clamp(r.Y,head,std::max(head,height-foot-r.Height));
    offset=std::clamp(offset+r.Y-top,0.f,limit);
    r.Y=top;
    const auto start=std::clamp(r.X,margin,std::max(margin,width-12-r.Width));
    sideways=std::clamp(sideways+r.X-start,0.f,reach);
    r.X=start;
    editTitle({},hit.group,r);
}
// Shared by the menu and the open folder. A group without a title shows nothing there, even under
// the mouse. Only the keyboard still shows where it is.
void paintTitle(Graphics& g,const wstring& folder,int group,const wstring& name,const RectF& r,bool hot) {
    if (editing && editing->group==group && editing->folder==folder) {
        box(g,{r.X,r.Y,r.Width,32},panel,0);
        box(g,{r.X,r.Y+31,r.Width,2},editing->invalid?0xffb18c:0xbad7ff,0);
        if (editing->invalid)
            label(g,tr(L"Enter a name that is not already in use."),{r.X+4,r.Y+33,r.Width-8,20},12,0xffcfad);
        return;
    }
    if (hot) {
        SolidBrush highlight(Color(30,255,255,255));
        g.FillRectangle(&highlight,r);
    }
    label(g,groupTitle(name),{r.X,r.Y,r.Width-6,r.Height},15,0xffffff);
}

void finishAnimation() {
    KillTimer(hwnd,frameTimer);
    gesture.reset();
}

RECT pixelBounds(RectF r) {
    // Include the outline, shadow and fractional DPI rounding on both sides.
    r.Inflate(8,8);
    return {static_cast<LONG>(std::floor(r.X*dpi)),static_cast<LONG>(std::floor(r.Y*dpi)),
            static_cast<LONG>(std::ceil(r.GetRight()*dpi)),static_cast<LONG>(std::ceil(r.GetBottom()*dpi))};
}
void invalidateHot(const Hit& hit) {
    if (hit.kind==Nothing) return;
    auto r=hit.rect;
    if (hit.group<0) r.Width=232;
    auto pixels=pixelBounds(r);
    InvalidateRect(hwnd,&pixels,FALSE);
}

void setHover(const Hit& hit) {
    if (hover==hit && hover.button==hit.button) return;
    invalidateHot(hover);
    invalidateHot(focus);
    focus={};
    hover=hit;
    invalidateHot(hover);
}

bool carried(const Hit& hit) {
    return dragging && pressed.group==hit.group && (pressed.kind==Heading || pressed==hit);
}
// Cover both ends of each path, including the last frame when the animation
// stops. Capture the old damage before changing the target or releasing.
RectF motionBounds() {
    auto& motion=*gesture;
    RectF area;
    auto include=[&area](RectF r) {
        r.Offset(-sideways,-offset);
        if (area.IsEmptyArea()) area=r;
        else RectF::Union(area,area,r);
    };
    for (const auto& hit:hits) {
        if (hit.group<0 || carried(hit)) continue;
        const auto& group=layout.groups[hit.group];
        auto a=motion.from.lookup(group,hit.index);
        if (hit.kind==Heading && !motion.to.headings.count(group.name)) {
            a.Height=50;
            include(a);
            continue;
        }
        auto b=motion.to.lookup(group,hit.index);
        if (a.X==b.X && a.Y==b.Y && a.Width==b.Width) continue;
        if (hit.kind==Heading) a.Height=b.Height=90;
        include(a);
        include(b);
    }
    if (dragging) {
        include(motion.floating(pressed.index));
        if (pressed.kind==Heading && motion.valid)
            include(motion.to.lookup(layout.groups[pressed.group],-1));
        if (const auto* created=motion.proposedGroup()) include(motion.to.lookup(*created,-1));
        if (motion.target.onto>=0) include(motion.original.tile(motion.target.destination,motion.target.onto));
        if (pressed.kind==TileHit && motion.valid && motion.target.vacant)
            include(motion.to.lookup(layout.groups[pressed.group],pressed.index));
    }
    return area;
}
void invalidateMotion() {
    auto bounds=motionBounds();
    if (bounds.IsEmptyArea()) return;
    auto pixels=pixelBounds(bounds);
    InvalidateRect(hwnd,&pixels,FALSE);
}

void preview(PointF p) {
    invalidateMotion();
    auto& motion=*gesture;
    motion.pointer=p;
    PointF probe{p.X+sideways,p.Y+offset};
    if (pressed.kind==Heading) {
        const auto floating=motion.floating(-1);
        probe={std::max(50.f,floating.X+25),std::max(12.f,floating.Y+25)};
    } else if (pressed.kind==TileHit) {
        // A tile that spans several places lands by its top left one, wherever it was taken:
        // the probe goes back from the place under the pointer to that one.
        const auto floating=motion.floating(pressed.index);
        const auto size=spanOf(tileOf(pressed),motion.original.across);
        const float step=motion.original.step;
        probe.X-=std::clamp(std::floor((probe.X-floating.X)/step),0.f,static_cast<float>(size.across-1))*step;
        probe.Y-=std::clamp(std::floor((probe.Y-floating.Y)/step),0.f,static_cast<float>(size.down-1))*step;
    }
    const auto find=[&](bool merge) {return motion.original.target(probe,pressed.kind==Heading,pressed.group,pressed.index,merge);};
    auto target=p.Y<head || p.Y>=height-foot?reorder::Target{}:
        find(pressed.kind==TileHit && !tileOf(pressed).folder() && !tileOf(pressed).widget());
    // A widget stays out of the folders, where a tile has a single place.
    if (target.onto>=0 && layout.groups[target.destination].tiles[target.onto].widget()) target=find(false);
    if (motion.target==target) {invalidateMotion();return;}
    motion.from.advance(motion.to,motion.progress());
    motion.target=target;
    motion.draft.groups=layout.groups;
    motion.valid=motion.original.project(motion.draft,pressed.group,pressed.index,target);
    // Tiles stay still under a folder drop. They close the gap after release.
    if (target.onto>=0) motion.to=reorder::Positions(layout.groups,motion.original);
    else motion.to=reorder::Positions(motion.draft.groups,
        boardOf(motion.draft.groups));
    motion.animate();
    invalidateMotion();
}

// Never update the live model during preview. A late Shell refresh stays
// pending until every animated item has stopped using its original identity.
void endGesture(bool commit,bool animateBack) {
    bool saveDrop=false;
    const auto oldLimit=limit;
    // Releasing at the initial place still takes the tile out of its folder.
    const bool taken=beforeTaking && commit && gesture && (gesture->valid || gesture->target.destination>=0);
    if (beforeTaking && !taken) animateBack=false;
    if (dragging) invalidateMotion();
    if (dragging && animateBack) {
        auto& motion=*gesture;
        motion.from.advance(motion.to,motion.progress());
        const auto& source=layout.groups[pressed.group];
        motion.startDrop(source);
        if (commit && motion.valid) {
            if (motion.target.onto>=0) motion.landInFolder();
            motion.commitDraft();
            saveDrop=true;
        } else {
            motion.to=reorder::Positions(layout.groups,motion.original);
        }
        // A vector swap keeps the source group alive in the draft.
        if (pressed.kind==Heading) motion.settlingGroup=layout.index(source.name);
        motion.animate();
        if (motion.progress()>=1.f) finishAnimation();
    } else finishAnimation();
    pressed=hover=focus={};
    dragging=false;
    KillTimer(hwnd,scrollTimer);
    if (GetCapture()==hwnd) ReleaseCapture();
    if (beforeTaking) {
        if (taken) saveDrop=true;
        else layout.groups=std::move(*beforeTaking);
        beforeTaking.reset();
    }
    if (saveDrop) save();
    arrangeHits();
    if (gesture && oldLimit==limit) invalidateMotion();
    else redraw();
    PostMessageW(hwnd,applyAsync,0,0);
}

void interruptGesture() {
    if (pressed.kind!=Nothing || gesture) endGesture(false,false);
}
// A tile under the mouse, with the button of its player when the mouse is on one.
Hit aimed(Hit hit,const PointF& p,int across) {
    if (hit.kind!=TileHit) return hit;
    const auto& tile=tileOf(hit);
    if (const auto track=noticeOf(tile).track)
        for (const auto button:{players::Button::Toggle,players::Button::Next})
            if (playerButton(*track,hit.rect,spanOf(tile,across),button).Contains(p)) hit.button=button;
    return hit;
}
Hit at(PointF p) {
    for (auto& hit : hits) {
        if (hit.group>=0 && (p.Y<head || p.Y>=height-foot || (sideways>0 && p.X<rail))) continue;
        if (hit.rect.Contains(p)) return aimed(hit,p,currentStyle().columns);
    }
    return {};
}
// ClearType spoils text on a ground that is not opaque: there it stays in shades of grey.
void setup(Graphics& g,bool opaque=false) {
    g.ScaleTransform(dpi,dpi);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    g.SetTextRenderingHint(opaque?textSmoothing():TextRenderingHintAntiAliasGridFit);
}

// The picture covers the work area. A smaller menu shows the part that is behind it: nothing is
// scaled again when its size changes.
RectF pictureArea() {
    if (IsRectEmpty(&workArea)) return {0,0,width,height};
    return {static_cast<float>(workArea.left-menuHome.left)/dpi,static_cast<float>(workArea.top-menuHome.top)/dpi,
            static_cast<float>(workArea.right-workArea.left)/dpi,static_cast<float>(workArea.bottom-workArea.top)/dpi};
}
void drawBackdrop(Graphics& g,const RectF& all) {
    const auto& a=currentStyle();
    g.Clear(Color(0xff000000|a.tint));
    if (wallpaper) {
        const auto w=static_cast<float>(wallpaper->GetWidth()),h=static_cast<float>(wallpaper->GetHeight());
        float s=std::max(all.Width/w,all.Height/h);
        g.SetInterpolationMode(InterpolationModeBilinear);
        // A blurred picture is small and much enlarged here: its edges repeat, or the border of
        // the menu would fade to black.
        const auto state=g.Save();
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        g.DrawImage(wallpaper.get(),RectF(all.X+(all.Width-w*s)/2,all.Y+(all.Height-h*s)/2,w*s,h*s),0.f,0.f,w,h,UnitPixel,&edges);
        g.Restore(state);
        SolidBrush shade(Color((a.shade*255u/100<<24)|a.tint));
        g.FillRectangle(&shade,all);
        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    }
}

void drawMini(Graphics& g,const Tile& tile,const RectF& slot) {
    auto image=images.find(key(tile));
    if (image!=images.end() && image->second) {
        auto& bitmap=*image->second;
        const auto w=static_cast<float>(bitmap.GetWidth()),h=static_cast<float>(bitmap.GetHeight());
        const float size=slot.Width/std::max(w,h);
        g.DrawImage(image->second.get(),RectF(slot.X+(slot.Width-w*size)/2,slot.Y+(slot.Height-h*size)/2,w*size,h*size));
    } else {
        box(g,slot,0x465b76,slot.Width*.18f);
        label(g,tile.app.name.substr(0,1),slot,slot.Width*.57f,ink,true,true);
    }
}

Picture folderContents(const Tile& folder) {
    const int side=folder.children.size()>4?3:2;
    const int shown=std::min(side*side,static_cast<int>(folder.children.size()));
    wstring content;
    for (int i=0;i<shown;++i) content+=key(folder.children[i])+L"\n";
    auto& image=miniatures[content];
    if (image) return image;
    constexpr int size=288;
    auto bitmap=std::make_shared<Bitmap>(size,size,PixelFormat32bppPARGB);
    if (bitmap->GetLastStatus()!=Ok) return {};
    Graphics g(bitmap.get());
    g.Clear(Color(0,0,0,0));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    const float cell=static_cast<float>(size)/static_cast<float>(side);
    for (int i=0;i<shown;++i) {
        const int column=i%side,row=i/side;
        drawMini(g,folder.children[i],{cell*(static_cast<float>(column)+.12f),
                 cell*(static_cast<float>(row)+.12f),cell*.76f,cell*.76f});
    }
    image=std::move(bitmap);
    return image;
}

// A side or a corner of the menu that the mouse holds. Windows can resize a window, but moves it
// and shows what it paints at different instants: the picture behind would jump. Meanwhile a
// layered window stands in for the menu: it takes its place, its size and its picture at once.
struct Pull {
    WPARAM side;
    POINT start;
    RECT from;
    HWND stand=nullptr; // From the first movement on.
    Images tiles{};     // Each tile, painted once.
    int steps=0;
    double longest=0;
    Pull(WPARAM held,const POINT& at,const RECT& place) : side(held),start(at),from(place) {}
    Pull(const Pull&)=delete;
    Pull& operator=(const Pull&)=delete;
    ~Pull() {if (stand) DestroyWindow(stand);}
};
std::unique_ptr<Pull> pull;

struct TilePreview { Tile tile; Picture image; };
std::optional<TilePreview> tilePreview;
// "size" gives the places the rectangle spans.
void paintTile(Graphics& g,const Tile& t,RectF r,bool hot,Span size={}) {
    // The mouse and the keyboard never light two tiles at once: a button under the mouse belongs to the lit one.
    const auto noticeOn=[hot](const Tile& tile) {
        auto notice=noticeOf(tile);
        if (hot) notice.pointed=hover.button;
        return notice;
    };
    if (tilePreview && tilePreview->tile.app.id==t.app.id) {
        drawTile(g,currentStyle(),tilePreview->tile,tilePreview->image,r,hot,false,size,TilePart::Whole,noticeOn(tilePreview->tile),
                 cardOf(currentStyle(),tilePreview->tile,size).get());
        return;
    }
    auto render=[&t,size,&noticeOn](Graphics& canvas,RectF rect,bool highlight,TilePart part=TilePart::Whole) {
        const auto it=images.find(key(t));
        auto image=it==images.end()?Picture{}:it->second;
        // Without an image, or if its file has become unreadable.
        if (showsContents(t) || (t.folder() && it!=images.end() && !image)) image=folderContents(t);
        drawTile(canvas,currentStyle(),t,image,rect,highlight,false,size,part,noticeOn(t),cardOf(currentStyle(),t,size).get());
    };
    const bool pulled=pull && pull->stand;
    if (!gesture && !pulled) {render(g,r,hot);return;}
    // Render once per moving/overlapping tile. Keep alpha so a translucent
    // tile can cross a different part of the wallpaper without a baked halo.
    // The caption is written on the menu itself, or it would lose ClearType during a move.
    // The hover stroke extends beyond the tile. Leave room for it and
    // keep the normal sprite distinct for the settling animation.
    const float pad=hot?2.f:0.f;
    auto& sprite=pulled?pull->tiles[t.app.id]:hot?gesture->hoveredTile:gesture->sprites[t.app.id];
    const int w=static_cast<int>(std::ceil((r.Width+2*pad)*dpi));
    const int h=static_cast<int>(std::ceil((r.Height+2*pad)*dpi));
    // The tiles may change their size at each step of a pull. They are stretched, and only
    // painted again when it has changed a lot: they are sharp again when the mouse lets go.
    if (pulled && sprite) {
        const int had=static_cast<int>(sprite->GetWidth());
        if (w*4>had*5 || w*2<had) sprite.reset();
    }
    if (!sprite) {
        auto image=std::make_shared<Bitmap>(w,h,PixelFormat32bppPARGB);
        if (image->GetLastStatus()!=Ok) {render(g,r,hot);return;}
        Graphics canvas(image.get());
        canvas.Clear(Color(0,0,0,0));
        setup(canvas);
        render(canvas,{pad,pad,r.Width,r.Height},hot,TilePart::Ground);
        sprite=std::move(image);
    }
    auto caption=r;
    r.Offset(-pad,-pad);
    const auto state=g.Save();
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    r.X=std::round(r.X*dpi)/dpi;
    r.Y=std::round(r.Y*dpi)/dpi;
    r.Width=static_cast<float>(w)/dpi;
    r.Height=static_cast<float>(h)/dpi;
    g.DrawImage(sprite.get(),r,0.f,0.f,static_cast<float>(sprite->GetWidth()),static_cast<float>(sprite->GetHeight()),UnitPixel);
    g.Restore(state);
    caption.X=r.X+pad;
    caption.Y=r.Y+pad;
    render(g,caption,false,TilePart::Caption);
}

// The open folder floats above the grid, which stays visible through it.
struct FolderView {
    static constexpr double inMs=170,outMs=130;
    wstring id;
    FolderGrid grid;
    bool open=true,ticking=false;
    double phase=0;
    Clock::time_point last=Clock::now();
    Picture frame{}; // Whole card, only while it grows or shrinks.
    Hit pressed{}; // Tile or title held by the mouse.
    bool lifted=false,leaving=false;
    PointF pointer{};
    // While something is lifted, the pointer is tested against the still grid.
    // The grid above then shows the proposal.
    std::unique_ptr<FolderGrid> still{};
    int sourceGroup=-1,sourceIndex=-1;
    reorder::Target target{};
    bool valid=false;
    reorder::Positions held{},from{}; // At the press, and at the start of the glide.
    bool gliding=false;
    RectF fromCard{};
    Clock::time_point changed{};

    float progress() const {return std::min(1.f,static_cast<float>(millis(changed)/glideMs));}
    // Closing leaves the last frame in place even if the layout has changed.
    bool complete() const {return open?phase>=1.:phase<=0.;}
    // Visits every title (index -1) and tile.
    template<class Visit> void each(const Visit& visit) const {
        for (int group=0;group<static_cast<int>(grid.groups.size());++group)
            for (int i=grid.shows(group)?-1:0;i<grid.board.blocks[group].count;++i) visit(group,i);
    }
    bool carries(int group,int index) const {
        if (!lifted) return false;
        const auto& source=still->groups[sourceGroup];
        const auto& owner=grid.groups[group];
        if (sourceIndex<0) return owner.name==source.name;
        return index>=0 && owner.tiles[index].app.id==source.tiles[sourceIndex].app.id;
    }
    RectF place(int group,int index) const {
        const auto& owner=grid.groups[group];
        if (carries(group,index)) {
            if (const auto* start=held.find(owner,index)) {
                auto r=*start;
                r.Offset(pointer.X-down.X,pointer.Y-down.Y);
                return r;
            }
        }
        const auto end=index<0?grid.heading(group):grid.tile(group,index);
        const auto* start=gliding?from.find(owner,index):nullptr;
        return start?reorder::Positions::blend(*start,end,progress()):end;
    }
    RectF card() const {return gliding?reorder::Positions::blend(fromCard,grid.card,progress()):grid.card;}
    reorder::Positions places() const {
        reorder::Positions all;
        each([&](int group,int i) {
            const auto& owner=grid.groups[group];
            if (i<0) all.headings.emplace(owner.name,place(group,i));
            else all.tiles.emplace(owner.tiles[i].app.id,place(group,i));
        });
        return all;
    }
};
std::unique_ptr<FolderView> folderView;
bool folderOpen() {return folderView && folderView->open;}

void invalidateFolder() {
    const auto& view=*folderView;
    auto area=view.grid.card;
    if (view.gliding) RectF::Union(area,area,view.fromCard);
    if (view.lifted) view.each([&](int group,int i) {
        if (view.carries(group,i)) RectF::Union(area,area,view.place(group,i));
    });
    const auto pixels=pixelBounds(area);
    InvalidateRect(hwnd,&pixels,FALSE);
}
void tickFolder() {
    auto& view=*folderView;
    if (!view.ticking) view.ticking=SetTimer(hwnd,folderTimer,USER_TIMER_MINIMUM,nullptr)!=0;
    if (!view.ticking) {view.phase=view.open?1.:0.;view.gliding=false;}
}
void dropFolder() {
    if (!folderView) return;
    if (editing && !editing->folder.empty()) finishTitle(EndEdit::Blur);
    KillTimer(hwnd,folderTimer);
    folderView.reset();
    if (hover.child>=0) hover={};
    if (focus.child>=0) focus={};
    redraw();
}
// The tile of a folder in the menu.
Hit folderTile(const wstring& id) {
    for (int g=0;g<static_cast<int>(layout.groups.size());++g) {
        const auto& tiles=layout.groups[g].tiles;
        const auto it=std::find_if(tiles.begin(),tiles.end(),[&](const Tile& t){return t.app.id==id;});
        if (it!=tiles.end()) return {TileHit,g,static_cast<int>(it-tiles.begin())};
    }
    return {};
}
FolderGrid folderGrid(const Tile& folder,const FolderGrid* held=nullptr,const SizeF& extra={}) {
    const auto board=boardOf(layout.groups);
    PointF icon{width/2,height/2};
    if (const auto hit=folderTile(folder.app.id);hit.kind==TileHit) {
        const auto r=board.tile(hit.group,hit.index);
        icon={r.X+r.Width/2-sideways,r.Y+r.Height/2-offset};
    }
    return {folderGroups(folder),board,icon,held,extra};
}
void openFolder(wstring id) {
    interruptGesture();
    const auto* tile=layout.find(id);
    if (!tile || !tile->folder()) return;
    dropFolder();
    tileTip.clear();
    hover=focus={};
    folderView=std::make_unique<FolderView>(FolderView{std::move(id),folderGrid(*tile)});
    BOOL animate=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
    if (animate) tickFolder();
    else folderView->phase=1;
    redraw();
}
// Glide the tiles, the titles and the card from where they are now.
void glideFolder(FolderGrid next) {
    auto& view=*folderView;
    invalidateFolder();
    auto start=view.places();
    view.fromCard=view.card();
    view.grid=std::move(next);
    view.from=std::move(start);
    view.gliding=true;
    view.changed=view.last=Clock::now();
    tickFolder();
    invalidateFolder();
}
// Losing the capture calls this function again, with nothing left to do.
void endLift(bool commit) {
    if (!folderOpen()) return;
    auto& view=*folderView;
    bool changed=false;
    if (view.lifted) {
        if (auto* tile=layout.find(view.id);tile && tile->folder()) {
            changed=commit && view.valid;
            if (changed) storeGroups(*tile,view.grid.ordered());
            glideFolder(folderGrid(*tile));
        }
        view.lifted=false;
        view.still.reset();
    }
    view.pressed={};
    if (GetCapture()==hwnd) ReleaseCapture();
    if (changed) save();
}
// Recompute the card after one of its tiles was edited or removed.
void refreshFolder() {
    if (!folderOpen()) return;
    const auto* tile=layout.find(folderView->id);
    if (!tile || !tile->folder()) {dropFolder();return;}
    if (folderView->lifted) {
        folderView->lifted=false;
        folderView->still.reset();
        endLift(false);
    }
    folderView->grid=folderGrid(*tile);
    folderView->gliding=false;
    folderView->frame.reset();
}
void drawCard(Graphics& g) {
    const auto& view=*folderView;
    const auto* tile=layout.find(view.id);
    if (!tile || static_cast<int>(tile->children.size())!=view.grid.count) return;
    const auto& a=currentStyle();
    const auto card=view.card();
    const bool edited=tilePreview && tilePreview->tile.app.id==view.id;
    const auto [color,opacity]=folderFill(a,edited?tilePreview->tile:*tile);
    const auto alpha=static_cast<unsigned>(opacity)*255u/100u;
    SolidBrush fill(Color((alpha<<24u)|color));
    g.FillRectangle(&fill,card);
    Pen outline(Color(95,255,255,255),1);
    g.DrawRectangle(&outline,card);
    const auto paint=[&](bool carried) {
        int child=0;
        view.each([&](int group,int i) {
            const auto& owner=view.grid.groups[group];
            const Kind kind=i<0?Heading:TileHit;
            const int item=i<0?group:child++;
            if (view.carries(group,i)!=carried) return;
            const auto lit=[&](const Hit& hit) {return hit.kind==kind && hit.child==item;};
            const bool hot=lit(hover) || lit(focus) || (carried && i>=0 && view.sourceIndex>=0);
            if (i<0) paintTitle(g,view.id,group,owner.name,view.place(group,i),hot && (!untitled(owner.name) || lit(focus)));
            else paintTile(g,owner.tiles[i],view.place(group,i),hot,spanOf(owner.tiles[i],view.grid.board.across));
        });
    };
    paint(false);
    if (view.lifted && !view.leaving) paint(true);
}
void renderFolder() {
    auto& view=*folderView;
    if (view.frame) return;
    const auto& card=view.grid.card;
    auto image=std::make_shared<Bitmap>(static_cast<int>(std::ceil((card.Width+4)*dpi)),
                                        static_cast<int>(std::ceil((card.Height+4)*dpi)),PixelFormat32bppPARGB);
    if (image->GetLastStatus()!=Ok) return;
    Graphics canvas(image.get());
    canvas.Clear(Color(0,0,0,0));
    setup(canvas);
    canvas.TranslateTransform(2-card.X,2-card.Y);
    drawCard(canvas);
    view.frame=std::move(image);
}
void drawFolder(Graphics& g) {
    if (folderView->open && folderView->complete()) {drawCard(g);return;}
    renderFolder();
    const auto& view=*folderView;
    if (!view.frame) return;
    const auto shown=static_cast<float>(view.phase*view.phase*(3-2*view.phase));
    if (shown<=0) return;
    const float scale=.15f+.85f*shown;
    const auto& card=view.grid.card;
    const float w=(card.Width+4)*scale,h=(card.Height+4)*scale;
    // Grow from the folder icon, even when an edge keeps the card off centre.
    const auto& origin=view.grid.origin;
    const float x=origin.X+(card.X+card.Width/2-origin.X)*shown;
    const float y=origin.Y+(card.Y+card.Height/2-origin.Y)*shown;
    const RectF area(x-w/2,y-h/2,w,h);
    ColorMatrix opacity={{{1,0,0,0,0},{0,1,0,0,0},{0,0,1,0,0},{0,0,0,shown,0},{0,0,0,0,1}}};
    ImageAttributes attributes;
    attributes.SetColorMatrix(&opacity);
    g.DrawImage(view.frame.get(),area,0.f,0.f,static_cast<float>(view.frame->GetWidth()),
                static_cast<float>(view.frame->GetHeight()),UnitPixel,&attributes);
}
void closeFolder() {
    if (!folderOpen()) return;
    if (editing) finishTitle(EndEdit::Blur);
    if (!folderOpen()) return;
    auto& view=*folderView;
    tileTip.clear();
    hover=focus={};
    BOOL animate=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
    if (!animate) {dropFolder();return;}
    view.gliding=false;
    if (view.complete()) view.frame.reset();
    renderFolder();
    view.open=false;
    view.pressed={};
    view.lifted=false;
    view.last=Clock::now();
    tickFolder();
    redraw();
}
void folderTick() {
    auto& view=*folderView;
    const auto now=Clock::now();
    const auto elapsed=std::chrono::duration<double,std::milli>(now-std::exchange(view.last,now)).count();
    invalidateFolder();
    if (!view.complete()) view.phase=std::clamp(view.phase+elapsed/(view.open?FolderView::inMs:-FolderView::outMs),0.,1.);
    if (!view.complete()) return;
    if (!view.open) {dropFolder();return;}
    view.frame.reset();
    if (view.gliding && view.progress()<1.f) return;
    view.gliding=false;
    KillTimer(hwnd,folderTimer);
    view.ticking=false;
}
// A tile of the open folder, or the title of one of its groups.
Hit folderHit(Kind kind,int child) {
    auto hit=folderTile(folderView->id);
    if (hit.kind==Nothing || child<0) return {};
    hit.kind=kind;
    hit.child=child;
    hit.rect=kind==Heading?folderView->grid.heading(child):folderView->grid.tile(child);
    return hit;
}
Hit folderAt(const PointF& p) {
    const auto& grid=folderView->grid;
    if (const int title=grid.headingAt(p);title>=0) return folderHit(Heading,title);
    return aimed(folderHit(TileHit,grid.at(p)),p,grid.board.across);
}
void focusOn(const Hit& hit) {
    invalidateHot(focus);
    invalidateHot(hover);
    hover={};
    focus=hit;
    invalidateHot(focus);
}
void focusChild(int child) {
    focusOn(folderHit(TileHit,std::clamp(child,0,folderView->grid.count-1)));
}
// Tab also reaches the titles.
void focusNext(int step) {
    vector<Hit> stops;
    int child=0;
    folderView->each([&](int group,int i) {stops.push_back(i<0?folderHit(Heading,group):folderHit(TileHit,child++));});
    const auto count=static_cast<int>(stops.size());
    const auto current=static_cast<int>(std::find(stops.begin(),stops.end(),focus)-stops.begin());
    focusOn(stops[current==count?0:(current+step+count)%count]);
}
// Leaving the card hands the tile over to the ordinary grid gesture. It waits
// at the end of the group so that the tiles already in place do not shift.
void takeFromFolder(const PointF& p) {
    const auto source=folderHit(TileHit,folderView->pressed.child);
    folderView->leaving=true;
    const int child=source.child;
    closeFolder();
    if (source.kind!=TileHit) return;
    beforeTaking=layout.groups;
    auto& tiles=layout.groups[source.group].tiles;
    tiles.push_back(layout.take(source.group,source.index,child));
    pressed={TileHit,source.group,static_cast<int>(tiles.size())-1};
    arrangeHits();
    const auto side=std::find(hits.begin(),hits.end(),pressed)->rect.Width;
    pressed.rect={p.X-side/2,p.Y-side/2,side,side};
    down=p;
    gesture=std::make_unique<Gesture>();
    dragging=true;
    // The press inside the folder already owns the mouse capture.
    SetTimer(hwnd,scrollTimer,65,nullptr);
    preview(p);
    redraw();
}
// Free space is added around the groups so that there is always room for another one.
void beginLift() {
    auto& view=*folderView;
    const auto* tile=layout.find(view.id);
    if (!tile || !tile->folder()) return;
    invalidateHot(hover);
    hover=focus={};
    tileTip.clear();
    const auto& board=view.grid.board;
    if (view.pressed.kind==Heading) {
        view.sourceGroup=view.pressed.child;
        view.sourceIndex=-1;
    } else std::tie(view.sourceGroup,view.sourceIndex)=view.grid.locate(view.pressed.child);
    const auto& source=board.blocks[view.sourceGroup].bounds;
    const SizeF extra=view.sourceIndex<0?SizeF(source.Width+board.gutter,source.Height+board.spacingY):
                                         SizeF(2*board.step+board.gutter,board.slotHeight());
    view.still=std::make_unique<FolderGrid>(folderGrid(*tile,&view.grid,extra));
    view.held=view.places();
    view.target={};
    view.valid=false;
    view.pointer=down;
    glideFolder(*view.still);
    view.lifted=true;
}
void dragInFolder(const PointF& p) {
    auto& view=*folderView;
    const bool title=view.sourceIndex<0;
    RectF card;
    RectF::Union(card,view.still->card,view.grid.card);
    card.Inflate(10,10);
    if (!title && !card.Contains(p)) {takeFromFolder(p);return;}
    invalidateFolder();
    view.pointer=p;
    auto probe=p;
    if (title) {
        const auto r=*view.held.find(view.still->groups[view.sourceGroup],-1);
        probe={r.X+p.X-down.X+25,r.Y+p.Y-down.Y+25};
    }
    const auto target=view.still->target(probe,title,view.sourceGroup,view.sourceIndex);
    if (!(target==view.target)) {
        view.target=target;
        Layout draft;
        draft.groups=view.still->groups;
        view.valid=view.still->board.project(draft,view.sourceGroup,view.sourceIndex,target);
        glideFolder({*view.still,view.valid?std::move(draft.groups):view.still->groups});
    }
    invalidateFolder();
}
void folderMove(const PointF& p,const MSG& msg) {
    auto& view=*folderView;
    if (view.pressed.kind!=Nothing && !view.lifted && (std::abs(p.X-down.X)>5 || std::abs(p.Y-down.Y)>5)) beginLift();
    if (view.lifted) {
        SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));
        dragInFolder(p);
        return;
    }
    const auto h=folderAt(p);
    if (!busy && !editing && view.pressed.kind==Nothing) tileTip.track(h,msg);
    setHover(h);
    SetCursor(LoadCursorW(nullptr,h.kind==Nothing?IDC_ARROW:IDC_HAND));
}
void click(Hit h);
void folderRelease(const PointF& p) {
    const auto& view=*folderView;
    const auto source=view.pressed;
    if (source.kind==Nothing) return;
    const bool moved=view.lifted;
    endLift(true);
    if (const auto released=folderAt(p);!moved && released==source && released.button==source.button) click(source);
}

void invalidateResults() {
    if (!finder) return;
    auto bounds=pixelBounds(finder->card);
    InvalidateRect(hwnd,&bounds,FALSE);
}
void filterPrograms(bool keepSelection) {
    if (!finder) return;
    const auto query=finder->text();
    if (query.empty()) {
        // Do not launch the previous selection while EDIT finishes EN_CHANGE.
        finder->rows.clear();
        PostMessageW(hwnd,queryEmptied,0,0);
        return;
    }
    const auto programs=std::atomic_load(&installed);
    invalidateResults();
    // After the applications: what the text runs as a command, then the settings of Windows.
    auto more=findCommand(query);
    const auto pages=findSettings(query);
    more.insert(more.end(),pages.begin(),pages.end());
    finder->filter(programs && !programs->apps.empty()?programs->apps:catalog,query,keepSelection,more);
    invalidateResults();
    icons();
}
void endSearch() {
    if (!finder) return;
    if (GetCapture()==hwnd) ReleaseCapture();
    if (GetActiveWindow()==hwnd && GetFocus()==finder->field) SetFocus(hwnd);
    finder.reset();
    icons();
    redraw();
}
void typeInMenu(WPARAM ch,LPARAM flags) {
    if (editing || busy || pressed.kind!=Nothing || dragging || ch==127 || (folderView && folderView->pressed.kind!=Nothing)) return;
    if (ch<32 && ch!=22 && ch!=VK_BACK) return;
    if (!finder) {
        if (ch==VK_SPACE || ch==VK_BACK) return;
        interruptGesture();
        dropFolder();
        auto search=std::make_unique<Search>(SizeF(width,height));
        if (!search->create(hwnd,L"",dpi,search->input(),{19,256})) return;
        hover=focus={};
        finder=std::move(search);
        redraw();
        ShowWindow(finder->field,SW_SHOW);
        SetFocus(finder->field);
    }
    // WM_CHAR is already translated by Windows. Don't lose the first
    // character, or a burst queued for the menu before the edit got focus.
    SendMessageW(finder->field,WM_CHAR,ch,flags);
    if (!GetWindowTextLengthW(finder->field)) PostMessageW(hwnd,queryEmptied,0,0);
}

void invalidateTree() {
    if (!drawer) return;
    auto bounds=pixelBounds(drawer->panel);
    InvalidateRect(hwnd,&bounds,FALSE);
}
void refreshTree() {
    if (!drawer) return;
    const auto source=std::atomic_load(&installed);
    if (source && !source->apps.empty()) drawer->load(*source);
    else if (!catalog.empty()) drawer->load({catalog,{},false});
    invalidateTree();
    icons();
}
void endTree() {
    if (!drawer) return;
    if (GetCapture()==hwnd) ReleaseCapture();
    drawer.reset();
    hover=focus={};
    icons();
    redraw();
}
void toggleTree() {
    if (drawer) {endTree();return;}
    dropFolder();
    hover=focus={};
    drawer=std::make_unique<Tree>(SizeF(width,height));
    refreshTree();
    redraw();
}
void drawProgramIcon(Graphics& g,const App& app,const RectF& slot) {
    wstring font;
    auto glyph=settingGlyph(app,font);
    constexpr wchar_t Prompt[]=L"\xE756",Opens[]=L"\xE8A7",Signs[]=L"Segoe MDL2 Assets";
    const bool terminal=opensTerminal(app);
    // A command without a program of its own shows a sign: a prompt when it opens a terminal.
    if (isCommand(app) && app.link.empty()) {glyph=terminal?Prompt:Opens;font=Signs;}
    if (glyph.empty()) {
        drawMini(g,Tile{app,{},{}},slot);
        if (terminal) {
            // A program that opens a terminal carries a small prompt on the corner of its icon.
            const float side=slot.Height*.56f;
            const RectF corner{slot.GetRight()-side+3,slot.GetBottom()-side+3,side,side};
            box(g,corner,panel,3);
            Font sign(Signs,side*.72f,FontStyleRegular,UnitPixel);
            StringFormat centred;
            centred.SetAlignment(StringAlignmentCenter);
            centred.SetLineAlignment(StringAlignmentCenter);
            SolidBrush brush(Color(0xff000000u|ink));
            g.DrawString(Prompt,-1,&sign,corner,&centred,&brush);
        }
        return;
    }
    // A page of Settings shows the character Windows gives it in its icon font.
    Font icons(font.c_str(),slot.Height*.7f,FontStyleRegular,UnitPixel);
    StringFormat centred;
    centred.SetAlignment(StringAlignmentCenter);
    centred.SetLineAlignment(StringAlignmentCenter);
    SolidBrush brush(Color(0xff000000u|ink));
    g.DrawString(glyph.c_str(),-1,&icons,slot,&centred,&brush);
}
void drawTree(Graphics& g) {
    const auto& tree=*drawer;
    const auto& p=tree.panel;
    SolidBrush shade(Color(120,0,0,0));
    g.FillRectangle(&shade,RectF(p.GetRight(),0,width-p.GetRight(),height));
    box(g,{0,0,50,height},0x151c25,0);
    box(g,p,0x1e2732,0);
    label(g,tree.index?tr(L"App index"):tr(L"All apps"),
          {p.X+20,0,p.Width-92,Tree::top},18,ink,true);
    const RectF jump{p.GetRight()-66,16,48,30};
    box(g,jump,tree.hovered==Tree::header?0x405a77:0x303f51,5);
    label(g,tree.index?tr(L"List"):tr(L"A–Z"),jump,14,0xb7d9ff,true,true);
    box(g,{p.X+16,Tree::top-2,p.Width-32,1},0x354352,0);
    if (tree.rows.empty()) {
        label(g,reading!=Reading::Idle?tr(L"Loading apps…"):tr(L"No apps available. Press F5 to try again."),
              {p.X+20,Tree::top+8,p.Width-40,46},14,dim);
        return;
    }
    if (tree.index) {
        for (int i=0;i<static_cast<int>(tree.sections.size());++i) {
            const auto cell=tree.letter(i);
            const int pos=tree.sections[i];
            box(g,cell,tree.hovered==pos || tree.selected==pos?0x405d80:0x303f51,4);
            label(g,tree.rows[pos].title,cell,19,ink,true,true);
        }
        return;
    }
    RectF dirty;
    g.GetVisibleClipBounds(&dirty);
    for (int i=tree.first;i<tree.end();++i) {
        const auto& entry=tree.rows[i];
        const auto r=tree.row(i);
        if (!r.IntersectsWith(dirty)) continue;
        if (tree.hovered==i || tree.selected==i)
            box(g,{r.X,r.Y+1,r.Width,r.Height-2},tree.selected==i?0x354e6e:0x303f51,4);
        if (entry.section()) {
            label(g,entry.title,{r.X+14,r.Y,80,r.Height},17,0x9acbff,true);
            continue;
        }
        const float x=r.X+10+static_cast<float>(std::min(7,entry.depth))*18;
        if (entry.folder()) {
            const bool open=tree.expanded.count(entry.key)!=0;
            box(g,{x+1,r.Y+10,12,8},0xe4ac48,2);
            box(g,{x+1,r.Y+13,26,17},0xe4ac48,2);
            box(g,{x+1,r.Y+(open?18.f:15.f),26,open?12.f:15.f},0xffda82,2);
            const float dx=r.GetRight()-20,dy=r.Y+r.Height/2,sign=open?-1.f:1.f;
            Pen arrow(Color(255,215,223,236),1.5f);
            g.DrawLine(&arrow,dx-5,dy-sign*2,dx,dy+sign*3);
            g.DrawLine(&arrow,dx,dy+sign*3,dx+5,dy-sign*2);
        } else drawProgramIcon(g,entry.app,{x,r.Y+6,28,28});
        label(g,entry.title,{x+40,r.Y,r.GetRight()-x-(entry.folder()?76.f:48.f),r.Height},15,ink);
    }
    if (tree.count()>tree.capacity) {
        const auto span=height-Tree::top-8;
        const auto len=std::max(20.f,span*static_cast<float>(tree.capacity)/static_cast<float>(tree.count()));
        const auto y=Tree::top+(span-len)*static_cast<float>(tree.first)/static_cast<float>(tree.count()-tree.capacity);
        box(g,{p.GetRight()-7,y,3,len},0x8899ac,1);
    }
}

void drawSearch(Graphics& g) {
    const auto& s=*finder;
    const auto& r=s.card;
    SolidBrush shade(Color(115,0,0,0));
    g.FillRectangle(&shade,RectF(0,0,width,height));
    box(g,{r.X-1,r.Y-1,r.Width+2,r.Height+2},0x495361,11);
    box(g,r,panel,10);
    Pen lens(Color(255,172,211,255),1.8f);
    g.DrawEllipse(&lens,r.X+20,r.Y+19,14.f,14.f);
    g.DrawLine(&lens,r.X+32,r.Y+31,r.X+39,r.Y+38);
    const auto x=s.closeBox();
    if (s.hovered==Search::clear) box(g,x,0x354151,6);
    label(g,L"×",x,24,ink,false,true);
    box(g,{r.X+14,r.Y+57,r.Width-28,2},0x90bff0,1);
    label(g,tr(L"Apps and settings"),{r.X+21,r.Y+61,r.Width-110,38},14,ink,true);
    if (s.rows.empty()) {
        const auto ready=std::atomic_load(&installed);
        const bool available=(ready && !ready->apps.empty()) || !catalog.empty();
        const auto msg=available?tr(L"No apps found"):
            reading!=Reading::Idle?tr(L"Looking for apps…"):tr(L"App list unavailable. Press F5 to try again.");
        label(g,msg,{r.X+22,r.Y+100,r.Width-44,48},15,dim);
        return;
    }
    label(g,to_wstring(s.count()),{r.GetRight()-74,r.Y+61,56,38},14,dim,false,true);
    for (int i=s.first;i<s.end();++i) {
        const auto row=s.row(i);
        const auto& app=s.rows[i];
        if (s.selected==i || s.hovered==i) {
            box(g,{row.X,row.Y+1,row.Width,row.Height-2},s.selected==i?0x344964:0x2d3948,6);
            if (s.selected==i) box(g,{row.X+1,row.Y+13,3,26},0x90bff0,1);
        }
        drawProgramIcon(g,app,{row.X+14,row.Y+10,32,32});
        // A setting or a command says what it is on the right, where the name leaves room for it.
        const bool command=isCommand(app);
        const bool tagged=i!=s.selected && (command || isSetting(app));
        label(g,app.name,{row.X+60,row.Y,row.Width-(tagged?196.f:110.f),row.Height},16,ink,i==s.selected);
        if (tagged) label(g,command?tr(L"Command"):tr(L"Setting"),{row.GetRight()-120,row.Y,108,row.Height},13,dim,false,true);
        if (i==s.selected) label(g,L"↵",{row.GetRight()-45,row.Y,34,row.Height},17,dim,false,true);
    }
    if (s.count()>s.capacity) {
        const auto unit=(Search::step*static_cast<float>(s.capacity))/static_cast<float>(s.count());
        box(g,{r.GetRight()-7,r.Y+100+unit*static_cast<float>(s.first),3,unit*static_cast<float>(s.capacity)},0x91a0b2,1);
    }
}

void draw(Graphics& g,bool hasBackdrop=false) {
    setup(g,true);
    if (!hasBackdrop) drawBackdrop(g,pictureArea());
    if (finder) {drawSearch(g);return;}
    RectF dirty;
    g.GetVisibleClipBounds(&dirty);
    dirty.Inflate(2,2);
    if (layout.groups.empty() && layout.initialized) {
        label(g,tr(L"No tiles"),{margin,head+56,width-2*margin,40},19,ink,true);
        label(g,tr(L"Open All apps or start typing, then right-click an app to pin it."),
              {margin,head+98,width-2*margin,36},14,dim);
    } else if (layout.groups.empty()) {
        label(g,failure.empty()?tr(L"Importing Windows tiles…"):tr(L"Could not import the tiles"),
              {margin,head+56,width-2*margin,40},19,ink,true);
        label(g,failure.empty()?tr(L"Your apps will appear here."):tr(L"Press F5 to try again, or add a tile."),
              {margin,head+98,width-2*margin,26},14,dim);
    }
    auto state=g.Save();
    g.SetClip(sideways>0?RectF(rail,head,width-rail,height-head-foot):RectF(0,head,width,height-head-foot));
    const float progress=gesture?gesture->progress():1.f;
    auto paintItem=[&](const Hit& hit,bool moving) {
        const auto& group=layout.groups[hit.group];
        auto r=hit.rect;
        if (moving) {
            const auto pos=gesture->floating(hit.index);
            r.X=pos.X-sideways;
            r.Y=pos.Y-offset;
        } else if (gesture) {
            if (hit.kind==Heading && !gesture->to.headings.count(group.name)) return;
            auto pos=reorder::Positions::blend(gesture->from.lookup(group,hit.index),
                                               gesture->to.lookup(group,hit.index),progress);
            r.X=pos.X-sideways;
            r.Y=pos.Y-offset;
            r.Width=pos.Width;
        }
        if (r.GetBottom()+42<head || r.Y>=height-foot || r.GetRight()<0 || r.X>=width) return;
        auto bounds=r;
        if (hit.kind==Heading) bounds.Height+=42;
        if (!bounds.IntersectsWith(dirty)) return;
        const bool hot=moving?pressed.kind==TileHit:!gesture && (hover==hit || focus==hit);
        if (hit.kind==Heading) {
            paintTitle(g,{},hit.group,group.name,r,hot && (!untitled(group.name) || focus==hit));
        } else {
            paintTile(g,group.tiles[hit.index],r,hot,spanOf(group.tiles[hit.index],currentStyle().columns));
        }
    };
    // Paint the lifted item last, including the entire group during landing.
    const int settling=gesture?gesture->settlingGroup:-1;
    for (const auto& hit:hits)
        if (hit.group>=0 && hit.group!=settling && !carried(hit)) paintItem(hit,false);
    if (folderView) drawFolder(g);
    if (dragging && gesture->target.onto>=0) {
        auto r=gesture->original.tile(gesture->target.destination,gesture->target.onto);
        r.Offset(-sideways,-offset);
        r.Inflate(5,5);
        SolidBrush light(Color(38,255,255,255));
        g.FillRectangle(&light,r);
        box(g,r,0xeeeeee,0,true);
    }
    if (dragging) {
        if (pressed.kind==Heading && gesture->valid) {
            const auto& group=layout.groups[pressed.group];
            SolidBrush hint(Color(24,255,255,255));
            for (int i=0;i<static_cast<int>(group.tiles.size());++i) {
                auto tile=gesture->to.lookup(group,i);
                tile.Offset(-sideways,-offset);
                g.FillRectangle(&hint,tile);
            }
        }
        if (pressed.kind==TileHit && gesture->valid && gesture->target.vacant) {
            // Nothing else moves towards an empty place: show where the tile will land.
            auto place=gesture->to.lookup(layout.groups[pressed.group],pressed.index);
            place.Offset(-sideways,-offset);
            SolidBrush hint(Color(24,255,255,255));
            g.FillRectangle(&hint,place);
        }
        if (const auto* created=gesture->proposedGroup()) {
            const auto& group=gesture->to.lookup(*created,-1);
            auto tile=gesture->to.lookup(*created,0);
            tile.Offset(-sideways,-offset);
            SolidBrush hint(Color(24,255,255,255));
            g.FillRectangle(&hint,tile);
            label(g,created->name,{group.X-sideways,group.Y-offset,group.Width,50},15,dim);
        }
    }
    if (dragging || settling>=0) {
        for (const auto& hit:hits)
            if (hit.group>=0 && (hit.group==settling || carried(hit))) paintItem(hit,dragging);
    }
    if (limit>0) {
        float viewport=height-head-foot;
        float len=std::max(24.f,viewport*viewport/(viewport+limit));
        box(g,{width-9,head+(viewport-len)*offset/limit,3,len},0x9ca5ae,2);
    }
    if (reach>0) {
        const float viewport=width-rail-12;
        const float len=std::max(24.f,viewport*viewport/(viewport+reach));
        box(g,{rail+(viewport-len)*sideways/reach,height-foot-5,len,3},0x9ca5ae,2);
    }
    g.Restore(state);

    if (drawer) drawTree(g);
    Font glyphs(L"Segoe MDL2 Assets",16,FontStyleRegular,UnitPixel);
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    for (auto& hit : hits) {
        if (hit.group>=0) continue;
        auto r=hit.rect;
        if (dirty.X>234 || r.GetBottom()<dirty.Y || r.Y>dirty.GetBottom()) continue;
        bool hot=hover==hit || focus==hit;
        PCWSTR icon=L"",title=L"";
        switch (hit.kind) {
        case Applications:icon=L"\xe700";title=tr(L"All apps");break;
        case Refresh:icon=L"\xe72c";title=tr(L"Refresh pins");break;
        case Style:title=tr(L"Tile in Start settings");break;
        case WindowsSettings:icon=L"\xe713";title=tr(L"Windows settings");break;
        case Docs:icon=L"\xe8a5";title=tr(L"Documents");break;
        case Photos:icon=L"\xeb9f";title=tr(L"Pictures");break;
        case Account:icon=L"\xe77b";title=tr(L"User");break;
        case Power:icon=L"\xe7e8";title=tr(L"Power");break;
        default:continue;
        }
        if (hot && !drawer) {
            box(g,{0,r.Y,232,r.Height},0x292c33,0);
            label(g,title,{50,r.Y,178,r.Height},14,ink);
        } else if (hot) box(g,r,0x354151,0);
        const bool active=drawer && hit.kind==Applications;
        if (active) box(g,{0,r.Y,4,r.Height},0x1895db,0);
        SolidBrush fg(Color(active?0xff72ceff:0xffffffff));
        if (hit.kind==Style) {
            // Three sliders distinguish the menu preferences from the Windows gear.
            for (int i=0;i<3;++i) {
                const float y=r.Y+18.f+5.f*static_cast<float>(i);
                box(g,{r.X+17,y,16,1},0xffffff,0);
                box(g,{r.X+(i==1?26.f:20.f),y-1.6f,4,4},0xffffff,2);
            }
        } else g.DrawString(icon,-1,&glyphs,r,&center,&fg);
    }
    if (drawer) return;
    if (!failure.empty() || !keyboardOK || (!buttonOK && layout.initialized)) {
        const auto problem=keyboardOK?tr(L"Start button unavailable"):tr(L"Windows key unavailable");
        label(g,failure.empty()?problem:tr(failure.c_str()),{margin,10,width-margin-12,26},13,0xffcf84);
    }
}
void paintRegion(HDC dc,const RECT& client,const RECT& area) {
    const auto x=area.left,y=area.top,w=area.right-x,h=area.bottom-y;
    if (w<=0 || h<=0) return;
    const auto text=textSmoothing();
    if (cacheOffset!=offset || cacheSideways!=sideways || cacheWidth!=width || cacheHeight!=height || cacheDpi!=dpi || cacheText!=text) forgetFrame();
    const bool neutral=hover.kind==Nothing && focus.kind==Nothing && !gesture && !editing && !finder && !drawer && !folderView;
    const bool reuse=neutral && cached;
    Surface frame(dc,w,h,reuse?std::exchange(cached,nullptr):nullptr);
    if (!frame.previous) return;
    arrangeHits();
    if (!reuse) {
        if (wallpaper && !backdrop) {
            const auto all=pictureArea();
            auto layer=std::make_unique<Surface>(dc,static_cast<int>(std::lround(all.Width*dpi)),static_cast<int>(std::lround(all.Height*dpi)));
            if (layer->previous) {
                Graphics g(layer->dc);
                setup(g);
                drawBackdrop(g,{0,0,all.Width,all.Height});
                backdrop=std::move(layer);
            }
        }
        const bool restored=backdrop && BitBlt(frame.dc,0,0,w,h,backdrop->dc,x+menuHome.left-workArea.left,y+menuHome.top-workArea.top,SRCCOPY);
        Graphics g(frame.dc);
        g.TranslateTransform(-static_cast<float>(x),-static_cast<float>(y));
        draw(g,restored);
    }
    BitBlt(dc,x,y,w,h,frame.dc,reuse?x:0,reuse?y:0,SRCCOPY);
    if (reuse || (neutral && EqualRect(&area,&client))) {
        cached=frame.release();
        cacheOffset=offset; cacheSideways=sideways; cacheWidth=width; cacheHeight=height; cacheDpi=dpi; cacheText=text;
    }
}
void paint() {
    PAINTSTRUCT ps;
    auto dc=BeginPaint(hwnd,&ps);
    paintRegion(dc,{0,0,menuHome.right-menuHome.left,menuHome.bottom-menuHome.top},ps.rcPaint); // Even if a slide has it smaller.
    EndPaint(hwnd,&ps);
    if (diagnostic && IsWindowVisible(hwnd)) {
        static bool first=true,empty=true;
        if (first) {first=false; trace(L"first-frame\t"+to_wstring(sinceCreation()));}
        if (empty && tileCount()>0) {empty=false; trace(L"populated\t"+to_wstring(sinceCreation()));}
    }
}
struct MenuFade {
    bool open=false;
    double phase=0;
    static constexpr double inMs=140,outMs=100;
    void advance(double elapsedMs) {
        phase=std::clamp(phase+elapsedMs/(open?inMs:-outMs),0.,1.);
    }
    // How much of the way the menu has come, eased: 0 when it is away, 1 when it is in place.
    double shown() const {return phase*phase*(3-2*phase);}
    BYTE alpha() const {
        return static_cast<BYTE>(std::lround(255*shown()));
    }
    // What an animation makes of that instant. A menu that only slides is opaque as soon as it
    // has left, and one that only fades stays in its place. "travel" is the way a slide covers.
    BYTE alpha(Animation kind) const {return kind!=Animation::Slide?alpha():phase>0?255:0;}
    int offset(Animation kind,int travel) const {
        return kind==Animation::Fade?0:static_cast<int>(std::lround(travel*(1-shown())));
    }
    bool complete() const {return open?phase>=1.:phase<=0.;}
};
MenuFade fade;
Clock::time_point lastFade;
// The side of the screen that the taskbar keeps for itself, as a step toward it: where the work
// area stops short of the screen. Below when it does nowhere, as with a taskbar that hides.
POINT taskbarSide(const RECT& screen,const RECT& work) {
    if (work.bottom<screen.bottom) return {0,1};
    if (work.top>screen.top) return {0,-1};
    if (work.left>screen.left) return {-1,0};
    if (work.right<screen.right) return {1,0};
    return {0,1};
}
constexpr float slideTravel=40; // The way a sliding menu covers, before the scale of the screen.
POINT taskbarStep{0,1};
int slid=0;                     // How far from there it stands now, toward the taskbar.
// The part of the menu that shows when it stands that far from its place, toward the taskbar:
// the rest would cover the taskbar.
RECT uncovered(int distance) {
    RECT moved=menuHome,part{};
    OffsetRect(&moved,taskbarStep.x*distance,taskbarStep.y*distance);
    IntersectRect(&part,&moved,&workArea);
    OffsetRect(&part,-moved.left,-moved.top);
    return part;
}
// Windows 11 rounds the corners of the windows that let it, where it rounds any. Windows 10 knows
// nothing of it, and refuses.
bool corners(HWND window,bool rounded) {
    constexpr DWORD cornerPreference=33; // DWMWA_WINDOW_CORNER_PREFERENCE: this SDK does not name it yet.
    const int preference=rounded?2:1;    // DWMWCP_ROUND, DWMWCP_DONOTROUND
    return SUCCEEDED(DwmSetWindowAttribute(window,cornerPreference,&preference,sizeof(preference)));
}
// Only that part of the menu shows, or all of it without a region, which then belongs to Windows.
// Never both cut and rounded: the frame and the shadow would keep the size of the whole.
void cutMenu(HRGN seen) {
    if (seen) corners(hwnd,false);
    if (!SetWindowRgn(hwnd,seen,FALSE) && seen) DeleteObject(seen);
    if (!seen) corners(hwnd,!currentStyle().fullScreen);
}
// Stands the menu that far from its place. Windows moves the picture of the menu that it already
// has; only the strip that comes into view is drawn, from the picture the menu keeps of itself
// when it can.
void slide(int distance) {
    if (distance==slid) return;
    const RECT now=uncovered(distance),before=uncovered(slid);
    const auto cut=[&] {cutMenu(distance?CreateRectRgnIndirect(&now):nullptr);};
    const auto move=[distance](SIZE size,UINT flags) {
        SetWindowPos(hwnd,nullptr,menuHome.left+taskbarStep.x*distance,menuHome.top+taskbarStep.y*distance,size.cx,size.cy,SWP_NOZORDER|SWP_NOACTIVATE|flags);
    };
    // A menu that Windows may round gets smaller instead: it comes to the same with the taskbar
    // below, the only place it has on Windows 11, or on the right. Windows sizes a window one
    // picture after it moves it, so that the strip comes a little late: elsewhere, it is cut.
    if (!currentStyle().fullScreen && taskbarStep.x>=0 && taskbarStep.y>=0 && corners(hwnd,true)) move({now.right,now.bottom},0);
    // Never over the taskbar, even between the two calls: toward it, the cut comes first.
    else if (distance>slid) {cut();move({},SWP_NOSIZE);}
    else {move({},SWP_NOSIZE);cut();}
    RECT strip{};
    if (distance<slid && SubtractRect(&strip,&now,&before)) {
        InvalidateRect(hwnd,&strip,FALSE);
        UpdateWindow(hwnd);
    }
    slid=distance;
}
bool quitting=false;

void layer(bool enabled) {
    const auto old=static_cast<DWORD>(GetWindowLongPtrW(hwnd,GWL_EXSTYLE));
    auto style=old & ~static_cast<DWORD>(WS_EX_LAYERED|WS_EX_TRANSPARENT);
    if (enabled) {
        style|=DWORD{WS_EX_LAYERED};
        if (!fade.open) style|=DWORD{WS_EX_TRANSPARENT};
    }
    if (old!=style) SetWindowLongPtrW(hwnd,GWL_EXSTYLE,style);
}
void finishHide() {
    ShowWindow(hwnd,SW_HIDE);
    slide(0);
    if (settings) SetWindowPos(settings,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    layer(false);
    endTree();
    endSearch();
    finishTitle(EndEdit::Blur);
    interruptGesture();
    dropFolder();
    backdrop.reset();
    trace(L"hide");
    if (quitting) DestroyWindow(hwnd);
}
void updateFade() {
    const auto kind=currentStyle().animation;
    if (!fade.complete()) {
        // A menu that opens is drawn whole in its place before it shows: it moves from the next
        // step on, and is where that step has it before it shows there.
        slide(fade.phase>0?fade.offset(kind,static_cast<int>(std::lround(slideTravel*dpi))):0);
        if (SetLayeredWindowAttributes(hwnd,0,fade.alpha(kind),LWA_ALPHA)) return;
    }
    KillTimer(hwnd,fadeTimer);
    fade.phase=fade.open?1.:0.;
    if (!fade.open) {finishHide();return;}
    slide(0);
    if (!SetLayeredWindowAttributes(hwnd,0,255,LWA_ALPHA)) layer(false);
}
// Reverse from the last presented opacity. Keep the outgoing search or
// application list intact until the last frame and release its surface then.
void transition(bool open) {
    fade.open=open;
    KillTimer(hwnd,fadeTimer);
    BOOL animate=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
    if (animate && !fade.complete() && SetTimer(hwnd,fadeTimer,USER_TIMER_MINIMUM,nullptr)) {
        layer(true);
        lastFade=Clock::now();
        updateFade();
    } else {
        fade.phase=open?1.:0.;
        if (open) layer(false);
        else finishHide();
    }
}
// Where the menu stands in the work area. "size" is that of a menu that does not fill it, and
// "button" the Start button, empty when it is not known: the menu then goes to the left.
RECT placed(const RECT& work,const SIZE& size,const Appearance& a,const POINT& taskbar,const RECT& button) {
    if (a.fullScreen) return work;
    const LONG wide=work.right-work.left,tall=work.bottom-work.top;
    LONG w=std::min(size.cx,wide);
    const LONG h=std::min(size.cy,tall);
    LONG x=0,y=0;
    if (a.across==Across::Center) x=(wide-w)/2;
    else if (a.across==Across::Right) x=wide-w;
    else if (a.across==Across::StartButton && taskbar.x) x=taskbar.x>0?wide-w:0; // Beside a taskbar that stands on that side.
    else if (a.across==Across::StartButton && !IsRectEmpty(&button)) {
        // Always against the button. Narrower for a time when there is less room than its width,
        // but never too narrow to be used.
        x=std::clamp(button.left-work.left,0L,std::max(0L,wide-std::lround(300*dpi)));
        w=std::min(w,wide-x);
    }
    if (a.down==Down::Center) y=(tall-h)/2;
    else if (a.down==Down::Bottom) y=tall-h;
    return {work.left+x,work.top+y,work.left+x+w,work.top+y+h};
}
RECT menuPlace() {
    // The first time, about two groups across.
    SIZE size{std::lround(static_cast<float>(layout.menuWidth)*dpi),std::lround(static_cast<float>(layout.menuHeight)*dpi)};
    if (!size.cx) size.cx=std::min(std::lround(1000*dpi),(workArea.right-workArea.left)*55/100);
    if (!size.cy) size.cy=(workArea.bottom-workArea.top)*7/10;
    return placed(workArea,size,currentStyle(),taskbarStep,startRect());
}
// The size alone: Windows is told afterwards.
void resize(const RECT& place) {
    menuHome=place;
    width=static_cast<float>(place.right-place.left)/dpi;
    height=static_cast<float>(place.bottom-place.top)/dpi;
}
void takePlace(UINT flags=0) {
    slid=0;
    cutMenu(nullptr);
    // Once open, it stays behind the settings.
    if (fade.open) flags|=SWP_NOZORDER;
    SetWindowPos(hwnd,HWND_TOPMOST,menuHome.left,menuHome.top,menuHome.right-menuHome.left,menuHome.bottom-menuHome.top,SWP_NOACTIVATE|flags);
}
// What stands over the tiles goes away before they are laid out for another size.
void clearBoard() {
    tileTip.clear();
    endTree();
    endSearch();
    finishTitle(EndEdit::Blur);
    interruptGesture();
    dropFolder();
}
void endPull(bool keep=true);
void position() {
    endPull(false);
    clearBoard();
    backdrop.reset();
    dpi=GetDpiForWindow(hwnd)/96.f;
    SystemParametersInfoW(SPI_GETWORKAREA,0,&workArea,0);
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    taskbarStep=GetMonitorInfoW(MonitorFromRect(&workArea,MONITOR_DEFAULTTOPRIMARY),&screen)?taskbarSide(screen.rcMonitor,workArea):POINT{0,1};
    resize(menuPlace());
    takePlace();
}
// The settings or the Start button have changed while the menu is open.
void follow() {
    if (!fade.open || pull) return;
    const auto place=menuPlace();
    if (EqualRect(&place,&menuHome)) {
        // A menu pulled to the whole work area may still become a full screen one.
        if (!slid) cutMenu(nullptr);
        return;
    }
    position();
    redraw();
}
// The part of the menu under that point of the screen, for Windows: a side or a corner that can
// be pulled, or the inside. The sides that hold the menu in its place cannot.
LRESULT sideAt(const POINT& p,const RECT& menu,const Appearance& a) {
    if (a.fullScreen || !PtInRect(&menu,p)) return HTCLIENT;
    const auto thick=std::lround(6*dpi);
    const bool freeLeft=a.across==Across::Center || a.across==Across::Right,freeRight=a.across!=Across::Right,
               freeTop=a.down!=Down::Top,freeBottom=a.down!=Down::Bottom;
    const auto within=[&](LONG depth) {
        struct {bool left,top,right,bottom;} sides{freeLeft && p.x<menu.left+depth,freeTop && p.y<menu.top+depth,
                                                   freeRight && p.x>=menu.right-depth,freeBottom && p.y>=menu.bottom-depth};
        return sides;
    };
    // A corner is easier to catch than a side: it reaches twice as far along both.
    const auto on=within(thick),by=within(2*thick);
    if ((on.left && by.top) || (on.top && by.left)) return HTTOPLEFT;
    if ((on.right && by.top) || (on.top && by.right)) return HTTOPRIGHT;
    if ((on.left && by.bottom) || (on.bottom && by.left)) return HTBOTTOMLEFT;
    if ((on.right && by.bottom) || (on.bottom && by.right)) return HTBOTTOMRIGHT;
    return on.left?HTLEFT:on.right?HTRIGHT:on.top?HTTOP:on.bottom?HTBOTTOM:HTCLIENT;
}
// The menu once that side has been pulled that far. It stays in the work area.
RECT pulledTo(RECT menu,WPARAM side,const POINT& by,const RECT& work,const Appearance& a) {
    const auto stretch=[](LONG& low,LONG& high,bool first,bool last,LONG step,LONG start,LONG end,bool centred) {
        if (!first && !last) return;
        const LONG least=std::min(std::lround(leastMenu*dpi),end-start);
        if (centred) {
            // Both sides move alike.
            const LONG size=std::clamp(high-low+(last?2:-2)*step,least,end-start);
            low=start+(end-start-size)/2;
            high=low+size;
        } else if (first) low=std::clamp(low+step,start,std::max(start,high-least));
        else high=std::clamp(high+step,std::min(end,low+least),end);
    };
    stretch(menu.left,menu.right,side==HTLEFT || side==HTTOPLEFT || side==HTBOTTOMLEFT,side==HTRIGHT || side==HTTOPRIGHT || side==HTBOTTOMRIGHT,
            by.x,work.left,work.right,a.across==Across::Center);
    stretch(menu.top,menu.bottom,side==HTTOP || side==HTTOPLEFT || side==HTTOPRIGHT,side==HTBOTTOM || side==HTBOTTOMLEFT || side==HTBOTTOMRIGHT,
            by.y,work.top,work.bottom,a.down==Down::Center);
    return menu;
}
// Paints the menu aside, then shows it in the window that stands in for it.
bool showPull() {
    const auto before=Clock::now();
    const RECT all{0,0,menuHome.right-menuHome.left,menuHome.bottom-menuHome.top};
    const HDC dc=GetDC(hwnd);
    const Surface frame(dc,all.right,all.bottom);
    ReleaseDC(hwnd,dc);
    if (!frame.previous) return false;
    paintRegion(frame.dc,all,all);
    POINT place{menuHome.left,menuHome.top},from{};
    SIZE size{all.right,all.bottom};
    if (!UpdateLayeredWindow(pull->stand,nullptr,&place,&size,frame.dc,&from,0,nullptr,ULW_OPAQUE)) return false;
    ++pull->steps;
    pull->longest=std::max(pull->longest,millis(before));
    return true;
}
void beginPull() {
    clearBoard();
    hover=focus={};
    static const ATOM type=[] {
        WNDCLASSEXW wc{};
        wc.cbSize=sizeof(wc);
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=DefWindowProcW;
        wc.lpszClassName=L"TileinStart.Pull";
        return RegisterClassExW(&wc);
    }();
    pull->stand=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT,MAKEINTATOM(type),L"",WS_POPUP,
        0,0,0,0,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!pull->stand) return;
    corners(pull->stand,true);
    // Painted before it is seen, and right above the menu: the settings stay in front.
    if (!showPull()) {
        DestroyWindow(std::exchange(pull->stand,nullptr));
        return;
    }
    SetWindowPos(pull->stand,GetWindow(hwnd,GW_HWNDPREV),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    DwmFlush();
    // The menu is seen no more, but keeps the mouse and the keyboard.
    cutMenu(CreateRectRgn(0,0,0,0));
}
// To that point of the menu, whose own window has not moved.
void movePull(POINT p) {
    ClientToScreen(hwnd,&p);
    const auto place=pulledTo(pull->from,pull->side,{p.x-pull->start.x,p.y-pull->start.y},workArea,currentStyle());
    if (EqualRect(&place,&menuHome)) return;
    if (!pull->stand) beginPull();
    if (!pull->stand) return;
    resize(place);
    showPull();
}
// The menu takes the place it was given, or goes back to the one it had.
void endPull(bool keep) {
    if (!pull) return;
    const auto done=std::move(pull);
    if (GetCapture()==hwnd) ReleaseCapture();
    if (!done->stand) return;
    if (!keep) resize(done->from);
    forgetFrame();
    takePlace(SWP_NOCOPYBITS|SWP_NOREDRAW);
    InvalidateRect(hwnd,nullptr,FALSE);
    UpdateWindow(hwnd);
    GdiFlush();
    DwmFlush(); // On screen before what stood in for it goes.
    if (!keep) return;
    trace(L"resized\t"+to_wstring(menuHome.right-menuHome.left)+L"\t"+to_wstring(menuHome.bottom-menuHome.top)+L"\t"+to_wstring(done->steps)+L"\t"+to_wstring(done->longest));
    // A side that did not move keeps the size it was given, even where there is no room for it now.
    if (menuHome.right-menuHome.left!=done->from.right-done->from.left) layout.menuWidth=static_cast<int>(std::lround(width));
    if (menuHome.bottom-menuHome.top!=done->from.bottom-done->from.top) layout.menuHeight=static_cast<int>(std::lround(height));
    save();
}
void focusMenu(bool userRequest) {
    SetForegroundWindow(hwnd);
    // A background launch can leave focus with the previous application.
    // Only switch windows for an explicit Start gesture.
    if (userRequest && GetForegroundWindow()!=hwnd) SwitchToThisWindow(hwnd,FALSE);
    SetFocus(hwnd);
}
bool startSurface(HWND window) {
    DWORD pid{};
    if (!window || !GetWindowThreadProcessId(window,&pid)) return false;
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return false;
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH]{};
    UINT32 length=ARRAYSIZE(family);
    const auto status=GetPackageFamilyName(process,&length,family);
    CloseHandle(process);
    return status==ERROR_SUCCESS && (same(family,L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy") ||
           same(family,L"Microsoft.Windows.Search_cw5n1h2txyewy") ||
           same(family,L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy"));
}
bool dismissStart() {
    const auto window=GetForegroundWindow();
    if (!startSurface(window)) return false;
    Microsoft::WRL::ComPtr<IAppVisibility> visibility;
    BOOL visible=FALSE;
    if (FAILED(CoCreateInstance(CLSID_AppVisibility,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&visibility))) ||
        FAILED(visibility->IsLauncherVisible(&visible)) || !visible) return false;
    INPUT escape[2]{};
    for (auto& i:escape) {
        i.type=INPUT_KEYBOARD;
        i.ki.wVk=VK_ESCAPE;
    }
    escape[1].ki.dwFlags=KEYEVENTF_KEYUP;
    return GetForegroundWindow()==window && SendInput(2,escape,sizeof(INPUT))==2;
}
// Every tile, those of the folders and the one being edited, with the most places that it can span.
template<class Look> void eachTile(Look look) {
    for (const auto& group:layout.groups) for (const auto& tile:group.tiles) {
        look(tile,spanOf(tile,currentStyle().columns));
        for (const auto& child:tile.children) look(child,spanOf(child,largestSpan));
    }
    if (tilePreview) look(tilePreview->tile,spanOf(tilePreview->tile,largestSpan));
}
// What the tiles show of the notifications, at the most.
int wantedNotifications() {
    int wanted=NoNotifications;
    eachTile([&](const Tile& tile,const Span&) {
        if (!tile.folder() && !tile.widget()) wanted=std::max(wanted,notificationMode(currentStyle(),tile));
    });
    return wanted;
}
// Whether a tile shows what its player plays.
bool wantsPlayers() {
    bool wanted=false;
    eachTile([&](const Tile& tile,const Span&) {
        wanted=wanted || (!tile.folder() && !tile.widget() && showsPlaying(currentStyle(),tile));
    });
    return wanted;
}
// What the tiles show has changed, not their places.
void repaintTiles() {
    if (gesture) {gesture->sprites.clear();gesture->hoveredTile.reset();}
    if (folderOpen()) folderView->frame.reset();
    tileTip.refresh();
    forgetFrame();
    redraw();
}
// The widgets of the tiles, which Windows only follows while the menu is open.
void readWidgets() {
    if (!fade.open) return;
    std::set<widgets::Choice> choices;
    eachTile([&](const Tile& tile,const Span& size) {
        if (auto choice=widgetOf(currentStyle(),tile,size)) choices.insert(std::move(*choice));
        if (tile.full) return;
        if (auto opened=widgetOf(currentStyle(),tile,{})) choices.insert(std::move(*opened));
    });
    widgets::show(choices);
}
// The applications of the Start menu and of the tiles.
vector<notifications::Entry> knownApplications() {
    vector<notifications::Entry> entries;
    Ids known;
    const auto apps=std::atomic_load(&installed);
    const auto add=[&](const App& app) {
        if (!known.insert(app.id).second) return;
        auto program=app.link; // The program itself for one without a shortcut.
        if (apps) if (const auto found=apps->programs.find(app.id);found!=apps->programs.end()) program=found->second;
        entries.push_back({app.id,app.name,std::move(program)});
    };
    if (apps) for (const auto& app:apps->apps) add(app);
    for (const auto& group:layout.groups) for (const auto& tile:group.tiles) {
        if (!tile.folder() && !tile.widget()) add(tile.app);
        for (const auto& child:tile.children) add(child.app);
    }
    return entries;
}
// Gives each application the notifications that are its own.
void sortNotifications() {
    const auto entries=knownApplications();
    decltype(messages) sorted;
    for (const auto& sender:received.senders) for (const auto& id:owners(sender,entries)) {
        auto& all=sorted[id];
        all.insert(all.end(),sender.messages.begin(),sender.messages.end());
    }
    for (auto& [id,all]:sorted) std::sort(all.begin(),all.end(),[](const auto& a,const auto& b) {
        return a.time!=b.time?a.time>b.time:a.id>b.id;
    });
    if (sorted==messages) return;
    messages=std::move(sorted);
    repaintTiles();
}
// When no tile shows any, nothing is read and nothing is kept.
void readNotifications(vector<std::uint32_t> removed={}) {
    if (const int wanted=wantedNotifications()) notifications::read(wanted==ReadNotifications,std::move(removed));
    else {
        received.senders.clear();
        sortNotifications();
    }
}
// Gives each application what it plays. The first track counts when it has several.
void sortPlayers() {
    const auto entries=heard.empty()?vector<notifications::Entry>{}:knownApplications();
    decltype(tracks) sorted;
    for (const auto& track:heard) for (const auto& id:owners({track->player,{},track->player,{}},entries)) sorted.emplace(id,track);
    if (sorted==tracks) return;
    tracks=std::move(sorted);
    repaintTiles();
}
// The players are followed while the menu is open. When no tile shows them, nothing is asked and
// nothing is kept.
void readPlayers() {
    if (!wantsPlayers()) {
        players::rest(true);
        heard.clear();
        sortPlayers();
    } else if (fade.open) players::follow();
}
void clearNotifications(const Tile& tile) {
    vector<std::uint32_t> ids;
    const auto collect=[&](const Tile& one) {
        if (const auto found=messages.find(one.app.id);found!=messages.end() && noticeOf(one).count)
            for (const auto& message:found->second) ids.push_back(message.id);
    };
    collect(tile);
    for (const auto& child:tile.children) collect(child);
    if (!ids.empty()) readNotifications(std::move(ids));
}
void showMenu(bool request=true,WPARAM release=0,bool nativeStart=false) {
    auto before=Clock::now();
    focus=hover={};
    followWallpaper();
    position();
    transition(true);
    ShowWindow(hwnd,SW_SHOW);
    // A launcher can override the first ShowWindow with STARTUPINFO/SW_HIDE.
    // This call is already in response to an explicit request for the grid.
    if (!IsWindowVisible(hwnd)) ShowWindow(hwnd,SW_SHOW);
    focusMenu(release!=0 || nativeStart);
    redraw();
    UpdateWindow(hwnd);
    lastFade=Clock::now();
    if (diagnostic && release) {
        LARGE_INTEGER now,hz;
        QueryPerformanceCounter(&now);QueryPerformanceFrequency(&hz);
        trace(L"release-paint\t"+to_wstring(1000.*(now.QuadPart-(LONGLONG)release)/hz.QuadPart));
    }
    trace(L"paint\t"+to_wstring(millis(before))+L"\t"+to_wstring(tileCount()));
    if (request) requestSync();
    // The icons of the taskbar may have moved the Start button since it was last looked for.
    if (!currentStyle().fullScreen) refreshButton();
    readNotifications();
    readPlayers();
    readWidgets();
    if (!lab && layout.style.updates) update::checkWhenDue();
}
// The widget that an icon has opened, in a window of its own. The menu closes for it, and it
// closes as soon as another window comes to the front.
struct OpenedWidget {
    HWND window{};
    Tile tile{};
    POINT icon{};        // The middle of the icon, on the screen.
    ULONGLONG since=0;
    bool framed=false;   // Windows draws no border around it.
    bool pressed=false;
};
OpenedWidget widgetShown;
void hideMenu() {
    if (!fade.open) return;
    endPull();
    tileTip.clear();
    interruptGesture();
    endLift(false);
    transition(false);
    players::rest();
    if (!widgetShown.window) widgets::rest();
}
void run(App app) {
    hideMenu();
    // A packaged app may already have a window while ActivateApplication is still waiting.
    // Each launch owns a copy of the target so a concurrent import can safely rearrange tiles.
    static UINT_PTR sequence=0;
    auto n=++sequence;
    auto& task=activations[n];
    task.name=app.name;
    task.worker=std::thread([n,app=std::move(app),&task]{
        auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        try {task.ok=launch(app);} catch (...) {}
        if (SUCCEEDED(hr)) CoUninitialize();
        PostMessageW(hwnd,launched,n,0);
    });
}
// "Widget" is the first one offered. The others follow it.
enum Action { Edit=1, Remove, Reload, Customize, Open, Dissolve, Clear, MoreWidgets, Widget };
// Of a folder or of a widget. That of an application comes from the Shell.
int tileMenu(const Tile& tile,const RectF& area,bool mouse) {
    POINT point{static_cast<LONG>((area.X+20)*dpi),static_cast<LONG>((area.Y+area.Height/2)*dpi)};
    if (mouse) GetCursorPos(&point);
    else ClientToScreen(hwnd,&point);
    HMENU menu=CreatePopupMenu();
    if (!menu) return 0;
    if (tile.folder()) AppendMenuW(menu,MF_STRING,Open,tr(L"Open folder"));
    AppendMenuW(menu,MF_STRING,Edit,tr(L"Customize…\tF2"));
    if (tile.folder()) AppendMenuW(menu,MF_STRING,Dissolve,tr(L"Move all tiles out of the folder"));
    else AppendMenuW(menu,MF_STRING,Remove,tr(L"Remove tile\tDel"));
    if (noticeOf(tile).count>0) AppendMenuW(menu,MF_STRING,Clear,tr(L"Clear notifications"));
    SetForegroundWindow(hwnd);
    const int id=sidebar::trackPopup(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point,hwnd);
    DestroyMenu(menu);
    PostMessageW(hwnd,WM_NULL,0,0);
    return id;
}
// The widgets offered while the menu of an empty place is open, and their list in it.
vector<App> offeredWidgets;
HMENU widgetList=nullptr;
// Fills the list when it opens, so that the menu itself never waits for Windows.
void listWidgets() {
    if (GetMenuItemCount(widgetList)) return;
    offeredWidgets.clear();
    for (const auto& offer:widgets::offers()) {
        auto name=offer.name;
        for (size_t at=0;(at=name.find(L'&',at))!=wstring::npos;at+=2) name.insert(at,1,L'&');
        const App app{widgetPrefix+offer.id,offer.name,{}};
        AppendMenuW(widgetList,layout.find(app.id)?MF_CHECKED|MF_GRAYED:MF_STRING,Widget+offeredWidgets.size(),name.c_str());
        offeredWidgets.push_back(app);
    }
    if (!offeredWidgets.empty()) AppendMenuW(widgetList,MF_SEPARATOR,0,nullptr);
    AppendMenuW(widgetList,MF_STRING,MoreWidgets,tr(L"Find more widgets…"));
}
int backgroundMenu(const POINT& point) {
    HMENU menu=CreatePopupMenu();
    if (!menu) return 0;
    widgetList=widgets::available()?CreatePopupMenu():nullptr;
    if (widgetList) AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(widgetList),tr(L"Add a widget"));
    AppendMenuW(menu,MF_STRING,Reload,tr(L"Refresh pins\tF5"));
    AppendMenuW(menu,MF_STRING,Customize,tr(L"Tile in Start settings…"));
    SetForegroundWindow(hwnd);
    int id=sidebar::trackPopup(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point,hwnd);
    DestroyMenu(menu); // Its list goes with it.
    widgetList=nullptr;
    PostMessageW(hwnd,WM_NULL,0,0);
    return id;
}
// Show the effect of the open folder settings behind their window.
wstring sampleFolder;
void openSample(const wstring& id) {
    if (!fade.open || folderOpen()) return;
    openFolder(id);
    if (folderOpen()) sampleFolder=id;
}
void closeSample() {
    if (folderOpen() && same(folderView->id,sampleFolder)) closeFolder();
    sampleFolder.clear();
}
bool sameFill(const Fill& a,const Fill& b) {return a.color==b.color && a.opacity==b.opacity;}
// Redraw from memory while dragging a slider. Only reload a changed wallpaper.
void previewStyle(const Appearance& next) {
    const auto& current=currentStyle();
    const bool source=next.wallpaper!=current.wallpaper || next.image!=current.image;
    const bool tint=next.tint!=current.tint || next.shade!=current.shade;
    const bool blur=next.blur!=current.blur;
    const bool folders=next.folderOpacity>=0 && !sameFill(folderFill(next),folderFill(current));
    const bool trimChanged=next.trim!=current.trim,noticed=next.notifications!=current.notifications;
    draftStyle=next;
    if (trimChanged) icons();
    if (noticed) readNotifications();
    readPlayers();
    readWidgets();
    if (folders && settings) {
        // Prefer a folder that follows the general setting.
        const Tile* sample=nullptr;
        for (const auto& group:layout.groups) for (const auto& tile:group.tiles)
            if (tile.folder() && (!sample || (sample->folderOpacity>=0 && tile.folderOpacity<0))) sample=&tile;
        if (sample) openSample(sample->app.id);
    }
    refreshFolder();
    if (source) backgroundImage();
    else if (blur) {
        // From the picture in memory: nothing is read again while the slider moves.
        wallpaper=blurred(sharp,next.blur);
        backdrop.reset();
    } else if (tint) backdrop.reset();
    forgetFrame();
    follow();
    redraw();
}
void enableStart() {
    if (customStart) return;
    startListening(hwnd);
    customStart=true;
    requestSync();
    // The names and keywords of the Windows settings, for the search. Read once.
    if (!settingsThread.joinable()) settingsThread=std::thread([] {
        const auto hr=RoInitialize(RO_INIT_MULTITHREADED);
        try {loadSettings();} catch (...) {}
        if (SUCCEEDED(hr)) RoUninitialize();
    });
    icons();
    backgroundImage();
}
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runName[]=L"TileinStart";
wstring loginCommand() {
    wchar_t file[MAX_PATH]{};
    const auto length=GetModuleFileNameW(nullptr,file,ARRAYSIZE(file));
    if (!length || length>=ARRAYSIZE(file)) return {};
    return L"\""+wstring(file,length)+L"\" --hidden";
}
bool startsAtLogin() {
    if (lab) return false;
    if (update::packaged()) return signin::task()==signin::Task::On;
    wchar_t value[MAX_PATH+1]{};
    DWORD size=sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,runKey,runName,RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS &&
           *value && same(value,loginCommand());
}
bool configureLogin(bool enable) {
    // Test profiles must never alter the user's sign-in preferences.
    if (lab) return true;
    if (update::packaged()) return (signin::turn(enable)==signin::Task::On)==enable;
    if (!enable) {
        const auto result=RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,runName);
        return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND || result==ERROR_PATH_NOT_FOUND;
    }
    const auto command=loginCommand();
    if (command.empty() || command.size()>MAX_PATH) return false;
    const auto bytes=static_cast<DWORD>((command.size()+1)*sizeof(wchar_t));
    return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,runName,REG_SZ,command.c_str(),bytes)==ERROR_SUCCESS;
}
// The first packages wrote the Run key, where Windows never saw it. The choice that their user
// had made goes to the startup task. An entry of the stand-alone program is left alone.
void adoptLogin() {
    wchar_t value[MAX_PATH+1]{};
    DWORD size=sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,runKey,runName,RRF_RT_REG_SZ,nullptr,value,&size)!=ERROR_SUCCESS || !StrStrIW(value,L"\\WindowsApps\\")) return;
    signin::turn(true);
    RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,runName);
}
void sayNotRegistered() {
    MessageBoxW(settings,update::packaged() && signin::task()==signin::Task::Refused?
        tr(L"The menu was changed for this session only. Tile in Start is turned off in the startup apps of Windows. Turn it on there: Settings > Apps > Startup."):
        tr(L"The menu was changed for this session only. Unable to change what starts when you sign in."),
        L"Tile in Start",MB_ICONWARNING);
}
bool switchStart() {
    const bool registered=configureLogin(!customStart);
    if (fade.open) hideMenu();
    if (customStart) {
        customStart=false;
        pendingStart=0;
        stopListening();
        buttonOK=false;
        forgetFrame();
    } else enableStart();
    if (!registered) sayNotRegistered();
    return customStart;
}
// The settings in progress are saved first: this program is closed to be replaced. It comes
// back on the tab that says which version runs, with the Start menu it has now.
void installUpdate() {
    if (draftStyle) {
        layout.style=*draftStyle;
        save();
    }
    update::install(customStart?L"--hidden --about":L"--about");
}
void finishSettings(bool commit) {
    settings=nullptr;
    update::cancel();
    if (draftStyle) {
        if (commit) {
            layout.style=*draftStyle;
            save();
            language::select(layout.style.language);
            forgetFrame();
            redraw();
        } else previewStyle(layout.style);
        draftStyle.reset();
        readWidgets();
    }
    closeSample();
    if (!customStart) PostMessageW(hwnd,WM_CLOSE,0,0);
    else if (fade.open) SetForegroundWindow(hwnd);
}
void showSettings(bool about=false) {
    if (!settings) {
        settings=editAppearance(layout.style,customStart,{previewStyle,switchStart,startsAtLogin,finishSettings,installUpdate});
        if (!settings) {
            MessageBoxW(hwnd,tr(L"Unable to open the settings."),L"Tile in Start",MB_ICONERROR);
            if (!customStart) PostMessageW(hwnd,WM_CLOSE,0,0);
            return;
        }
    }
    if (about) showAbout(settings);
    if (fade.open) SetWindowPos(settings,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    ShowWindow(settings,SW_SHOWNORMAL);
    SetForegroundWindow(GetLastActivePopup(settings));
}
// The notification of a version found by the weekly check. Its icon stands in the notification
// area for as long as the notification does.
NOTIFYICONDATAW updateIcon() {
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd=hwnd;
    icon.uID=1;
    return icon;
}
void announceUpdate(const update::Release& release) {
    auto icon=updateIcon();
    icon.uFlags=NIF_ICON|NIF_MESSAGE|NIF_INFO;
    icon.uCallbackMessage=updateNotice;
    icon.hIcon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1));
    icon.dwInfoFlags=NIIF_USER|NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(icon.szInfoTitle,L"Tile in Start",_TRUNCATE);
    wcsncpy_s(icon.szInfo,tr(L"Version {0} is available. Click here to see it in the settings.",update::text(release.version)).c_str(),_TRUNCATE);
    if (!Shell_NotifyIconW(NIM_ADD,&icon)) return;
    icon.uVersion=NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION,&icon);
}
void endAnnouncement() {
    auto icon=updateIcon();
    Shell_NotifyIconW(NIM_DELETE,&icon);
}
void previewTile(const Tile& tile,const Picture& image) {
    const auto* saved=layout.find(tile.app.id);
    const auto* before=tilePreview?&tilePreview->tile:saved;
    const bool recolored=before && tile.folder() &&
        !sameFill(folderFill(currentStyle(),tile),folderFill(currentStyle(),*before));
    const bool noticed=before && before->notifications!=tile.notifications;
    tilePreview=TilePreview{tile,image};
    if (noticed) readNotifications();
    // The size shows at once, and the tiles it pushes away with it. action() takes it back
    // when the editor is cancelled.
    if (auto* shown=layout.find(tile.app.id);shown && (shown->width!=tile.width || shown->height!=tile.height)) {
        shown->width=tile.width;
        shown->height=tile.height;
        arrangeHits();
    }
    readPlayers();
    if (tile.widget()) readWidgets();
    if (recolored) openSample(tile.app.id);
    refreshFolder();
    forgetFrame();
    redraw();
}
void action(Hit hit,int id) {
    if (busy) return;
    busy=true;
    trace(L"action\t"+to_wstring(id)+(hit.kind==TileHit?L"\t"+tileOf(hit).app.id:wstring()));
    bool changed=false;
    if (id==Reload) requestSync();
    else if (id==Customize) {
        tileTip.clear();
        focus=hover={};
        showSettings();
    } else if (hit.kind==TileHit) {
        auto& tile=tileOf(hit);
        if (id==Edit) {
            const auto previousKey=key(tile);
            const auto contents=tile.folder()?folderContents(tile):Picture{};
            const int wide=tile.width,tall=tile.height;
            changed=editTile(hwnd,tile,currentStyle(),previewTile,contents);
            if (!changed && (tile.width!=wide || tile.height!=tall)) {
                // The preview had resized the tile, in the menu or in its folder.
                tile.width=wide;
                tile.height=tall;
                arrangeHits();
                refreshFolder();
            }
            if (changed && tilePreview) {
                images.erase(previousKey);
                if (!contents || tilePreview->image!=contents) images[key(tile)]=tilePreview->image;
            }
            tilePreview.reset();
            closeSample();
            forgetFrame();
        } else if (tile.folder()) {
            if (id==Dissolve) {
                layout.dissolve(hit.group,hit.index);
                changed=true;
            }
        } else if (id==Remove) {
            if (layout.groups[hit.group].tiles.size()==1)
                boardOf(layout.groups).remember(layout.groups);
            layout.remove(hit.group,tile.app.id);
            changed=true;
        }
    }
    if (changed) {
        focus=hover={};
        refreshFolder();
        save();
        icons();
    }
    readPlayers();
    readWidgets();
    busy=false;
    apply();
    redraw();
}
bool pinProgram(Layout& target,const App& app) {
    if (app.id.empty() || target.find(app.id)) return false;
    auto group=target.index(L"New");
    if (group<0) {
        group=static_cast<int>(target.groups.size());
        target.groups.push_back({L"New",{}});
    }
    return target.add(group,app);
}
Hit programTile(const App& app) {
    arrangeHits();
    for (auto hit:hits) {
        if (hit.kind!=TileHit) continue;
        const auto& tile=tileOf(hit);
        if (same(tile.app.id,app.id)) return hit;
        for (int i=0;i<static_cast<int>(tile.children.size());++i)
            if (same(tile.children[i].app.id,app.id)) {hit.child=i;return hit;}
    }
    return {};
}
// Gives the focus to the tile of an application, and brings it into view.
void focusTile(const App& app) {
    focus=programTile(app);
    if (focus.kind==TileHit) {
        const auto x=focus.rect.X,y=focus.rect.Y;
        const auto visible=std::clamp(y,head,std::max(head,height-foot-focus.rect.Height));
        const auto shown=std::clamp(x,margin,std::max(margin,width-12-focus.rect.Width));
        if (visible!=y || shown!=x) {
            offset+=y-visible;
            sideways+=x-shown;
            focus=programTile(app);
        }
    }
    redraw();
}
// The popup pumps messages. Keep a copy even if the catalog refreshes meanwhile.
void applicationMenu(const App& app,const RectF& row,bool mouse,Hit tile={}) {
    if (busy || app.id.empty()) return;
    auto target=MenuTarget::Tile;
    if (tile.kind!=TileHit) {
        tile=programTile(app);
        target=tile.kind==TileHit?MenuTarget::PinnedApp:MenuTarget::UnpinnedApp;
    }
    POINT p{static_cast<LONG>((row.X+60)*dpi),static_cast<LONG>(row.GetBottom()*dpi)};
    if (mouse) GetCursorPos(&p);
    else ClientToScreen(hwnd,&p);
    busy=true;
    const auto choice=programMenu(hwnd,p,app,target,target==MenuTarget::Tile && noticeOf(tileOf(tile)).count>0);
    busy=false;
    if (choice==MenuChoice::PinTile) {
        if (pinProgram(layout,app)) save();
        endTree();
        endSearch();
        apply();
        focusTile(app);
        return;
    } else if (choice==MenuChoice::EditTile || choice==MenuChoice::UnpinTile) {
        endTree();
        endSearch();
        action(tile,choice==MenuChoice::EditTile?Edit:Remove);
    } else if (choice==MenuChoice::ClearNotifications) clearNotifications(tileOf(tile));
    else if (choice==MenuChoice::Invoked) {
        hideMenu();
        requestSync();
    }
    apply();
}
// The widget goes where a tile dropped at this point of the menu would. Where none can be
// dropped, it goes with the new applications.
void addWidget(const App& app,const PointF& p) {
    if (p.Y<head || p.Y>=height-foot || !boardOf(layout.groups).receive(layout,newTile(app),{p.X+sideways,p.Y+offset})) pinProgram(layout,app);
    trace(L"widget-added\t"+app.id);
    save();
    apply();
    readWidgets();
    focusTile(app);
}
void emptyMenu() {
    POINT point{};
    GetCursorPos(&point);
    auto inside=point;
    ScreenToClient(hwnd,&inside);
    busy=true;
    const int id=backgroundMenu(point);
    busy=false;
    if (id>=Widget) addWidget(offeredWidgets.at(static_cast<size_t>(id)-Widget),{static_cast<float>(inside.x)/dpi,static_cast<float>(inside.y)/dpi});
    else if (id==MoreWidgets) {
        hideMenu();
        ShellExecuteW(hwnd,L"open",widgets::store,nullptr,nullptr,SW_SHOWNORMAL);
    } else action({},id);
}

// Pass a snapshot. A modal Shell menu can dispatch a refresh or destroy either list.
void gridMenu(Hit hit,bool mouse) {
    if (busy || hit.kind==Heading) return;
    if (hit.kind==TileHit && (tileOf(hit).folder() || tileOf(hit).widget())) {
        busy=true;
        const int id=tileMenu(tileOf(hit),hit.rect,mouse);
        busy=false;
        if (id==Open) openFolder(tileOf(hit).app.id);
        else if (id==Dissolve || id==Edit || id==Remove) action(hit,id);
        else if (id==Clear) clearNotifications(tileOf(hit));
        apply();
    } else if (hit.kind==TileHit)
        applicationMenu(App(tileOf(hit).app),hit.rect,mouse,hit);
    else emptyMenu();
}
void resultMenu(int index,bool mouse=false) {
    // A setting or a command is not an application of the Start menu: nothing to pin or to uninstall.
    if (finder && index>=0 && index<finder->count() && !isSetting(finder->rows[index]) && !isCommand(finder->rows[index]))
        applicationMenu(App(finder->rows[index]),finder->row(index),mouse);
}
void treeMenu(int i,bool mouse) {
    if (!drawer->index && i>=0 && i<drawer->count())
        applicationMenu(App(drawer->rows[i].app),drawer->row(i),mouse);
}
void updateTree() {
    icons();
    invalidateTree();
}
void treeHover(int item) {
    if (drawer->hovered==item) return;
    drawer->hovered=item;
    invalidateTree();
}
void treeActivate(int item) {
    auto& t=*drawer;
    if (item==Tree::header && !t.sections.empty()) {
        t.index=!t.index;
        if (t.index) {
            auto it=std::upper_bound(t.sections.begin(),t.sections.end(),std::max(t.first,t.selected));
            t.selected=*(it-1);
        } else t.select(t.selected);
    } else if (item>=0 && item<t.count()) {
        if (!t.rows[item].app.id.empty()) {run(t.rows[item].app);return;}
        t.toggle(item);
    } else return;
    updateTree();
}
void treeKey(WPARAM vk) {
    if (busy) return;
    auto& t=*drawer;
    if (vk==VK_ESCAPE) {hideMenu();return;}
    if (vk==VK_F5) {requestSync();return;}
    if (vk==VK_APPS || (vk==VK_F10 && GetKeyState(VK_SHIFT)<0)) {treeMenu(t.selected,false);return;}
    if (vk==VK_RETURN || vk==VK_SPACE) {treeActivate(t.selected);return;}
    if (!t.count()) return;
    const int step=GetKeyState(VK_SHIFT)<0?-1:1;
    if (t.index) {
        int i=static_cast<int>(std::find(t.sections.begin(),t.sections.end(),t.selected)-t.sections.begin());
        const auto last=static_cast<int>(t.sections.size())-1;
        switch (vk) {
        case VK_UP:i-=6;break;
        case VK_DOWN:i+=6;break;
        case VK_LEFT:--i;break;
        case VK_RIGHT:++i;break;
        case VK_TAB:i+=step;break;
        case VK_HOME:i=0;break;
        case VK_END:i=last;break;
        case VK_BACK:treeActivate(Tree::header);return;
        default:return;
        }
        t.selected=t.sections[std::clamp(i,0,last)];
    } else {
        const int current=t.selected<0?t.first:t.selected;
        switch (vk) {
        case VK_UP:t.select(current-1);break;
        case VK_DOWN:t.select(current+1);break;
        case VK_TAB:t.select(current+step);break;
        case VK_HOME:t.select(0);break;
        case VK_END:t.select(t.count()-1);break;
        case VK_PRIOR:t.select(current-t.capacity);break;
        case VK_NEXT:t.select(current+t.capacity);break;
        case VK_LEFT:case VK_BACK:t.parent();break;
        case VK_RIGHT:
            if (t.rows[current].folder() && !t.expanded.count(t.rows[current].key)) t.toggle(current);
            else t.select(current+1);
            break;
        default:return;
        }
    }
    updateTree();
}

bool searchKey(WPARAM vk) {
    if (!finder || busy) return false;
    auto& s=*finder;
    int pos=s.selected;
    switch (vk) {
    case VK_ESCAPE:hideMenu();return true;
    case VK_RETURN:
        if (!s.rows.empty()) run(s.rows[pos]);
        return true;
    case VK_UP:--pos;break;
    case VK_DOWN:++pos;break;
    case VK_PRIOR:pos-=s.capacity;break;
    case VK_NEXT:pos+=s.capacity;break;
    case VK_TAB:pos+=GetKeyState(VK_SHIFT)<0?-1:1;break;
    case VK_APPS:resultMenu(pos);return true;
    case VK_F5:requestSync();return true;
    default:return false;
    }
    s.select(pos);
    invalidateResults();
    icons();
    return true;
}

void searchWheel(int delta) {
    auto& s=*finder;
    if (s.count()<=s.capacity) return;
    s.first=std::clamp(s.first-(delta>0?3:-3),0,s.count()-s.capacity);
    s.select(std::clamp(s.selected,s.first,s.end()-1));
    invalidateResults();
    icons();
}
void searchHover(int item) {
    if (finder->hovered==item) return;
    finder->hovered=item;
    invalidateResults();
}

void showSidebarMenu(const Hit& hit) {
    if (busy) return;
    const auto& button=hit.rect;
    POINT anchor{static_cast<LONG>((button.X+8)*dpi),static_cast<LONG>((button.Y-4)*dpi)};
    if (!ClientToScreen(hwnd,&anchor)) return;
    busy=true;
    const auto command=hit.kind==Account?sidebar::trackAccount(hwnd,anchor):sidebar::trackPower(hwnd,anchor);
    busy=false;
    if (command!=sidebar::Command::cancel) {
        hideMenu();
        if (const auto error=sidebar::execute(command)) {
            const auto message=tr(L"Windows could not perform this action. Code {0}.",to_wstring(error));
            MessageBoxW(hwnd,message.c_str(),L"Tile in Start",MB_ICONWARNING);
        }
    } else if (GetForegroundWindow()!=hwnd) hideMenu();
    apply();
}
// The page that the card of a widget gives. A card without one has nothing more to show.
wstring pageOf(const Tile& tile) {
    const auto card=cardOf(currentStyle(),tile,spanOf(tile,currentStyle().columns));
    return card?cards::link(card->body):wstring();
}
void openPage(const wstring& address) {
    if (address.empty()) return;
    hideMenu();
    if (widgetShown.window) DestroyWindow(widgetShown.window);
    ShellExecuteW(hwnd,L"open",address.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
}
// Over the icon, in the size of the widget. It only shrinks for a smaller screen.
void placeOpened() {
    const auto card=cardOf(currentStyle(),widgetShown.tile,{});
    const RECT& room=IsRectEmpty(&workArea)?menuHome:workArea;
    const float edge=FolderGrid::edge*dpi,tall=card?card->height:widgets::heights.at(static_cast<size_t>(widgetShown.tile.opens));
    const float left=static_cast<float>(room.left)+edge,top=static_cast<float>(room.top)+edge;
    const float right=static_cast<float>(room.right)-edge,bottom=static_cast<float>(room.bottom)-edge;
    const float scale=std::min({dpi,(right-left)/widgets::width,(bottom-top)/tall}),w=widgets::width*scale,h=tall*scale;
    const float x=std::max(left,std::min(static_cast<float>(widgetShown.icon.x)-w/2,right-w));
    const float y=std::max(top,std::min(static_cast<float>(widgetShown.icon.y)-h/2,bottom-h));
    SetWindowPos(widgetShown.window,nullptr,static_cast<int>(std::lround(x)),static_cast<int>(std::lround(y)),
                 static_cast<int>(std::lround(w)),static_cast<int>(std::lround(h)),SWP_NOZORDER|SWP_NOACTIVATE);
    InvalidateRect(widgetShown.window,nullptr,FALSE);
}
void paintOpened(HDC dc) {
    RECT r{};
    GetClientRect(widgetShown.window,&r);
    if (IsRectEmpty(&r)) return;
    const auto& a=currentStyle();
    Bitmap sheet(r.right,r.bottom,PixelFormat32bppRGB);
    {
        Graphics g(&sheet);
        setup(g,true);
        g.Clear(Color(255,0,0,0));
        const RectF area(0,0,static_cast<float>(r.right)/dpi,static_cast<float>(r.bottom)/dpi);
        const auto [color,opacity]=folderFill(a);
        SolidBrush fill(Color(((static_cast<unsigned>(opacity)*255u/100u)<<24u)|color));
        g.FillRectangle(&fill,area);
        const auto choice=widgetOf(a,widgetShown.tile,{});
        if (const auto card=choice?widgets::card(*choice):nullptr) cards::draw(g,*card,area);
        else label(g,widgetShown.tile.app.name,area,14,choice && choice->light?0x11151c:0xffffff,false,true);
        if (widgetShown.framed) {
            Pen outline(Color(95,128,128,128),1);
            g.DrawRectangle(&outline,RectF(0,0,area.Width-1/dpi,area.Height-1/dpi));
        }
    }
    Graphics(dc).DrawImage(&sheet,Rect(0,0,r.right,r.bottom));
}
LRESULT CALLBACK openedProcedure(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(wp)==WA_INACTIVE) PostMessageW(w,WM_CLOSE,0,0);
        break;
    case WM_DPICHANGED: case WM_DISPLAYCHANGE:PostMessageW(w,WM_CLOSE,0,0);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT painting{};
        const HDC dc=BeginPaint(w,&painting);
        paintOpened(dc);
        EndPaint(w,&painting);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr,pageOf(widgetShown.tile).empty()?IDC_ARROW:IDC_HAND));
        return TRUE;
    case WM_LBUTTONDOWN:
        // The second press of a double click on the icon asks for nothing more.
        widgetShown.pressed=GetTickCount64()-widgetShown.since>GetDoubleClickTime();
        return 0;
    case WM_LBUTTONUP:
        if (std::exchange(widgetShown.pressed,false)) openPage(pageOf(widgetShown.tile));
        return 0;
    case WM_KEYDOWN:
        if (wp==VK_ESCAPE) DestroyWindow(w);
        else if (wp==VK_RETURN || wp==VK_SPACE) openPage(pageOf(widgetShown.tile));
        return 0;
    case WM_DESTROY:
        widgetShown={};
        if (!fade.open) widgets::rest();
        return 0;
    default:break;
    }
    return DefWindowProcW(w,m,wp,lp);
}
void openWidget(const Hit& hit) {
    static const ATOM type=[] {
        WNDCLASSEXW wc{};
        wc.cbSize=sizeof(wc);
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=openedProcedure;
        wc.lpszClassName=L"TileinStart.Widget";
        return RegisterClassExW(&wc);
    }();
    if (widgetShown.window) DestroyWindow(widgetShown.window);
    const auto at=std::find(hits.begin(),hits.end(),hit);
    const auto& r=at==hits.end()?hit.rect:at->rect;
    const Tile tile=tileOf(hit);
    const HWND window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,MAKEINTATOM(type),tile.app.name.c_str(),WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!window) return;
    widgetShown={window,tile,{menuHome.left+std::lround((r.X+r.Width/2)*dpi),menuHome.top+std::lround((r.Y+r.Height/2)*dpi)},GetTickCount64(),!corners(window,true)};
    placeOpened();
    ShowWindow(window,SW_SHOW);
    SetForegroundWindow(window);
    hideMenu();
}
void click(Hit h) {
    if (drawer && h.kind!=Applications) endTree();
    switch (h.kind) {
    case TileHit:
        if (h.button!=players::Button::None) {if (const auto track=noticeOf(tileOf(h)).track) players::press(track->player,h.button);}
        else if (tileOf(h).folder()) openFolder(tileOf(h).app.id);
        else if (tileOf(h).full) openPage(pageOf(tileOf(h)));
        else if (tileOf(h).widget()) openWidget(h);
        else run(tileOf(h).app);
        break;
    case Refresh: requestSync();break;
    case Style: action({},Customize);break;
    case WindowsSettings:
        hideMenu();
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",L"ms-settings:",nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(hwnd,tr(L"Unable to open Windows settings."),L"Tile in Start",MB_ICONWARNING);
        break;
    case Account:case Power: showSidebarMenu(h);break;
    case Docs:case Photos: {
        PWSTR path=nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(h.kind==Docs?FOLDERID_Documents:FOLDERID_Pictures,0,nullptr,&path))) {
            hideMenu();ShellExecuteW(hwnd,L"open",path,nullptr,nullptr,SW_SHOWNORMAL);CoTaskMemFree(path);
        }
        break;
    }
    case Heading: beginTitle(h);break;
    case Applications: toggleTree();break;
    default:break;
    }
}
void keyDown(int k) {
    if (busy || pressed.kind!=Nothing) return;
    if (k==VK_ESCAPE) hideMenu();
    else if (k==VK_F5) requestSync();
    else if (k==VK_RETURN || k==VK_SPACE) {
        click(focus);
        if (folderOpen()) focusChild(0);
    }
    else if (k==VK_F2 && focus.kind==Heading) beginTitle(focus);
    else if (k==VK_F2 && focus.kind==TileHit) action(focus,Edit);
    else if (k==VK_DELETE && focus.kind==TileHit) action(focus,Remove);
    else if (k==VK_APPS || (k==VK_F10 && GetKeyState(VK_SHIFT)<0)) gridMenu(focus,false);
    else if (k==VK_NEXT || k==VK_PRIOR || k==VK_HOME || k==VK_END) {
        offset=k==VK_HOME?0:k==VK_END?limit:offset+(k==VK_NEXT?1:-1)*(height-head-foot-30);
        hover=focus={};redraw();
    } else if (k==VK_TAB || (k>=VK_LEFT && k<=VK_DOWN)) {
        auto it=std::find(hits.begin(),hits.end(),focus);
        int n=(int)hits.size();
        if (!n) return;
        int delta=(k==VK_LEFT || k==VK_UP || (k==VK_TAB && GetKeyState(VK_SHIFT)<0))?-1:1;
        int pos=it==hits.end()?(delta>0?0:n-1):((int)(it-hits.begin())+n+delta)%n;
        focus=hits[pos];hover={};
        if (focus.group>=0) {
            if (focus.rect.Y<head) offset+=focus.rect.Y-head;
            else if (focus.rect.GetBottom()>height-foot) offset+=focus.rect.GetBottom()-height+foot+6;
            if (focus.rect.X<margin) sideways+=focus.rect.X-margin;
            else if (focus.rect.GetRight()>width-12) sideways+=focus.rect.GetRight()-width+12;
        }
        redraw();
    }
}
// Escape closes the folder first, then the menu.
void folderKey(WPARAM vk) {
    if (busy) return;
    const auto& view=*folderView;
    if (vk==VK_ESCAPE) {
        if (view.lifted) endLift(false);
        else closeFolder();
        return;
    }
    if (view.pressed.kind!=Nothing) return;
    if (focus.kind==Heading && (vk==VK_RETURN || vk==VK_SPACE || vk==VK_F2)) {click(focus);return;}
    const int count=view.grid.count,current=focus.child;
    const bool chosen=focus.kind==TileHit && current>=0 && current<count;
    switch (vk) {
    case VK_F5:requestSync();return;
    case VK_RETURN:case VK_SPACE:if (chosen) click(focus);return;
    case VK_F2:if (chosen) action(focus,Edit);return;
    case VK_DELETE:if (chosen) action(focus,Remove);return;
    case VK_APPS:if (chosen) gridMenu(focus,false);return;
    case VK_F10:if (chosen && GetKeyState(VK_SHIFT)<0) gridMenu(focus,false);return;
    case VK_HOME:focusChild(0);return;
    case VK_END:focusChild(count-1);return;
    case VK_LEFT:focusChild(chosen?current-1:0);return;
    case VK_RIGHT:focusChild(chosen?current+1:0);return;
    case VK_UP:focusChild(chosen?view.grid.above(current):0);return;
    case VK_DOWN:focusChild(chosen?view.grid.below(current):0);return;
    case VK_TAB:focusNext(GetKeyState(VK_SHIFT)<0?-1:1);return;
    default:return;
    }
}
HBRUSH titleColors(HWND,HDC dc,HWND,int) {
    const auto bg=RGB(32,41,53);
    SetBkColor(dc,bg);
    SetTextColor(dc,RGB(255,255,255));
    SetDCBrushColor(dc,bg);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}
// Test profiles only. A test that moves the real mouse cannot see what an owner-drawn menu
// shows: on request, this writes one line for each thing it can aim at, with its rectangle in
// screen pixels, to scene.tsv in the profile. tests\ui reads it. Returns the number of the scene.
UINT sceneRequest=0;
LRESULT writeScene() {
    static LRESULT serial=0;
    wstring text;
    const auto field=[](wstring value) {
        for (auto& c:value) if (c==L'\t' || c==L'\n' || c==L'\r') c=L' ';
        return value;
    };
    const auto place=[](const RectF& r) {
        POINT corner{static_cast<LONG>(std::lround(r.X*dpi)),static_cast<LONG>(std::lround(r.Y*dpi))};
        ClientToScreen(hwnd,&corner);
        return to_wstring(corner.x)+L"\t"+to_wstring(corner.y)+L"\t"+to_wstring(std::lround(r.Width*dpi))+L"\t"+
               to_wstring(std::lround(r.Height*dpi));
    };
    // How many notifications the tile shows, and the last one.
    const auto noticed=[&](const Tile& tile) {
        const auto notice=noticeOf(tile);
        return to_wstring(notice.count)+L"\t"+(notice.latest.empty()?wstring():field(notice.latest.front().title)+L"\t"+field(notice.latest.front().body));
    };
    const bool visible=IsWindowVisible(hwnd)!=FALSE;
    text+=L"menu\t"+to_wstring(++serial)+L"\t"+to_wstring(visible)+L"\t"+place({0,0,width,height})+L"\t"+
          to_wstring(std::lround(offset))+L"\t"+to_wstring(std::lround(limit))+L"\t"+to_wstring(dragging)+L"\t"+
          to_wstring(applying || waiting || busy)+L"\t"+to_wstring(std::lround(sideways))+L"\t"+to_wstring(std::lround(reach))+L"\t"+
          to_wstring(readings)+L"\t"+to_wstring(reading!=Reading::Idle || waiting || again)+L"\n";
    const auto start=startRect();
    text+=L"button\t"+to_wstring(!IsRectEmpty(&start))+L"\t"+to_wstring(start.left)+L"\t"+to_wstring(start.top)+L"\t"+
          to_wstring(start.right-start.left)+L"\t"+to_wstring(start.bottom-start.top)+L"\n";
    if (visible) {
        static constexpr const wchar_t* sides[]={L"",L"",L"",L"applications",L"refresh",L"style",L"settings",L"account",L"power",L"documents",L"pictures"};
        for (const auto& hit:hits) {
            const bool known=hit.group>=0 && hit.group<static_cast<int>(layout.groups.size());
            if (hit.kind==Heading && known)
                text+=L"group\t"+to_wstring(hit.group)+L"\t"+place(hit.rect)+L"\t"+field(layout.groups[hit.group].name)+L"\n";
            else if (hit.kind==TileHit && known && hit.index>=0 && hit.index<static_cast<int>(layout.groups[hit.group].tiles.size())) {
                const auto& tile=layout.groups[hit.group].tiles[hit.index];
                text+=L"tile\t"+to_wstring(hit.group)+L"\t"+to_wstring(hit.index)+L"\t"+place(hit.rect)+L"\t"+to_wstring(tile.skip)+L"\t"+
                      to_wstring(tile.folder())+L"\t"+field(tile.app.id)+L"\t"+field(tile.title)+L"\t"+noticed(tile)+L"\n";
                // What its player plays, and where its two buttons stand.
                if (const auto track=noticeOf(tile).track) {
                    const auto button=[&](players::Button one) {return place(playerButton(*track,hit.rect,spanOf(tile,currentStyle().columns),one));};
                    text+=L"player\t"+field(tile.app.id)+L"\t"+field(track->title)+L"\t"+field(track->artist)+L"\t"+to_wstring(track->playing)+L"\t"+
                          to_wstring(track->cover!=nullptr)+L"\t"+button(players::Button::Toggle)+L"\t"+button(players::Button::Next)+L"\n";
                }
            } else if (hit.kind>=Applications && hit.kind<=Photos) text+=L"side\t"+wstring(sides[hit.kind])+L"\t"+place(hit.rect)+L"\n";
        }
        if (folderOpen()) {
            const auto& grid=folderView->grid;
            const auto* folder=layout.find(folderView->id);
            text+=L"folder\t"+place(grid.card)+L"\t"+field(folderView->id)+L"\n";
            for (int i=0;folder && i<grid.count && i<static_cast<int>(folder->children.size());++i)
                text+=L"child\t"+to_wstring(i)+L"\t"+place(grid.tile(i))+L"\t"+to_wstring(folder->children[i].newRow)+L"\t"+
                      field(folder->children[i].app.id)+L"\t"+field(folder->children[i].title)+L"\t"+noticed(folder->children[i])+L"\n";
        }
        if (finder) {
            text+=L"search\t"+place(finder->card)+L"\t"+to_wstring(finder->count())+L"\t"+field(finder->text())+L"\n";
            for (int i=finder->first;i<finder->end();++i)
                text+=L"row\t"+to_wstring(i)+L"\t"+place(finder->row(i))+L"\t"+to_wstring(i==finder->selected)+L"\t"+
                      field(finder->rows[i].id)+L"\t"+field(finder->rows[i].name)+L"\n";
        }
        if (focus.kind!=Nothing)
            text+=L"focus\t"+to_wstring(focus.kind==TileHit)+L"\t"+to_wstring(focus.group)+L"\t"+to_wstring(focus.index)+L"\t"+to_wstring(focus.child)+L"\t"+to_wstring(static_cast<int>(focus.kind))+L"\n";
        if (drawer) {
            // The rows of the list of applications: 0 a letter, 1 a folder, 2 an application.
            text+=L"drawer\t"+place(drawer->panel)+L"\t"+to_wstring(drawer->count())+L"\t"+to_wstring(drawer->index)+L"\n";
            for (int i=drawer->first;!drawer->index && i<drawer->end();++i) {
                const auto& row=drawer->rows[i];
                text+=L"branch\t"+to_wstring(i)+L"\t"+place(drawer->row(i))+L"\t"+to_wstring(i==drawer->selected)+L"\t"+
                      to_wstring(row.section()?0:row.folder()?1:2)+L"\t"+field(row.app.id)+L"\t"+field(row.title)+L"\n";
            }
        }
        if (editing) text+=L"editing\n";
    }
    std::string bytes(text.size()*4,0);
    bytes.resize(static_cast<size_t>(WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),bytes.data(),static_cast<int>(bytes.size()),nullptr,nullptr)));
    // Written aside, then put in place: the reader never sees half a scene.
    const auto file=directory/L"scene.tsv",draft=directory/L"scene.tmp";
    {
        std::ofstream out(draft,std::ios::binary);
        out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    }
    return MoveFileExW(draft.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING)?serial:0;
}
LRESULT CALLBACK procedure(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if (lab && sceneRequest && m==sceneRequest) return writeScene();
    PointF p(GET_X_LPARAM(lp)/dpi,GET_Y_LPARAM(lp)/dpi);
    if (m==WM_MOUSELEAVE || m==WM_MOUSEWHEEL || m==WM_LBUTTONDOWN || m==WM_RBUTTONDOWN ||
        m==WM_RBUTTONUP || m==WM_KEYDOWN || m==WM_CHAR || m==WM_CANCELMODE || m==WM_ACTIVATE)
        tileTip.clear();
    if (!fade.open && ((m>=WM_MOUSEFIRST && m<=WM_MOUSELAST) || m==WM_KEYDOWN || m==WM_CHAR)) return 0;
    LRESULT menuResult{};
    if (busy && lp && sidebar::tracking()) {
        if (m==WM_MEASUREITEM) {HANDLE_WM_MEASUREITEM(w,wp,lp,sidebar::measure);return TRUE;}
        if (m==WM_DRAWITEM) {HANDLE_WM_DRAWITEM(w,wp,lp,sidebar::draw);return TRUE;}
    }
    if (busy && forwardProgramMenu(m,wp,lp,menuResult)) return menuResult;
    if (m==taskbarCreated && taskbarCreated) {refreshButton();return 0;}
    if (pull) switch (m) {
    case WM_MOUSEMOVE:movePull({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return 0;
    case WM_LBUTTONUP:movePull({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});endPull();return 0;
    case WM_CAPTURECHANGED:endPull();return 0;
    case WM_KEYDOWN:
        if (wp==VK_ESCAPE) endPull(false);
        return 0;
    case WM_CHAR: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_RBUTTONDOWN: case WM_RBUTTONUP:return 0;
    default:break;
    }
    switch (m) {
    case WM_NCHITTEST:
        if (busy || dragging || !fade.open || !fade.complete()) break;
        return sideAt({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},menuHome,currentStyle());
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
        if (wp<HTLEFT || wp>HTBOTTOMRIGHT) break;
        if (!busy && !dragging) {
            pull=std::make_unique<Pull>(wp,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},menuHome);
            SetCapture(w);
        }
        return 0;
    case WM_INITMENUPOPUP:
        if (widgetList && wp==reinterpret_cast<WPARAM>(widgetList)) {listWidgets();return 0;}
        break;
    case WM_CTLCOLOREDIT:
        if ((editing && lp==reinterpret_cast<LPARAM>(editing->field)) ||
            (finder && lp==reinterpret_cast<LPARAM>(finder->field)))
            return HANDLE_WM_CTLCOLOREDIT(w,wp,lp,titleColors);
        break;
    case WM_COMMAND:
        if (finder && lp==reinterpret_cast<LPARAM>(finder->field) && HIWORD(wp)==EN_CHANGE) {
            filterPrograms(false);
            return 0;
        }
        if (editing && lp==reinterpret_cast<LPARAM>(editing->field) && HIWORD(wp)==EN_CHANGE) {
            const bool invalid=!editing->accepts(editing->value());
            if (editing->invalid!=invalid) {editing->invalid=invalid;redraw();}
            return 0;
        }
        break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:paint();return 0;
    case WM_SETTINGCHANGE:
        if (wp==SPI_SETDESKWALLPAPER) followWallpaper();
        [[fallthrough]];
    case WM_DISPLAYCHANGE:refreshButton();if (hwnd && fade.open) {position();redraw();}break;
    case WM_DPICHANGED:position();redraw();return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp)==WA_INACTIVE && !busy && fade.open &&
            (!settings || lp!=reinterpret_cast<LPARAM>(settings))) hideMenu();
        break;
    case WM_ACTIVATEAPP:
        if (!wp && settings && !busy && fade.open) hideMenu();
        break;
    case programsReady:refreshTree();filterPrograms(true);sortNotifications();sortPlayers();return 0;
    case notificationsRead:
        // Windows has answered a request for access, or the notifications have been read.
        if (wp) readNotifications();
        else if (auto found=notifications::take()) {
            if (found->accent!=received.accent) messages.clear(); // Everything is drawn again in the new colour.
            received=std::move(*found);
            if (!wantedNotifications()) received.senders.clear();
            sortNotifications();
        }
        return 0;
    case playersRead:
        if (wantsPlayers()) heard=players::take();
        sortPlayers();
        return 0;
    case widgetsRead:
        widgets::take();
        if (widgetShown.window) placeOpened();
        if (settings) showWidgets(settings);
        repaintTiles();
        // The editor of a tile shows it too.
        if (tilePreview) RedrawWindow(GetLastActivePopup(hwnd),nullptr,nullptr,static_cast<UINT>(RDW_INVALIDATE)|static_cast<UINT>(RDW_ALLCHILDREN));
        return 0;
    case queryEmptied:
        if (finder && !GetWindowTextLengthW(finder->field)) endSearch();
        return 0;
    case WM_CHAR:typeInMenu(wp,lp);return 0;
    case WM_KEYDOWN:
        if (finder) {searchKey(wp);return 0;}
        if (editing) {titleKey(wp);return 0;}
        if (drawer) {treeKey(wp);return 0;}
        if (folderOpen()) {folderKey(wp);return 0;}
        if (wp==VK_ESCAPE && pressed.kind!=Nothing) endGesture(false,true);
        else if (!dragging) {
            interruptGesture();
            keyDown(static_cast<int>(wp));
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (finder) {searchWheel(GET_WHEEL_DELTA_WPARAM(wp));return 0;}
        if (drawer) {
            if (!drawer->index) {
                drawer->scroll(GET_WHEEL_DELTA_WPARAM(wp)>0?-3:3);
                updateTree();
            }
            return 0;
        }
        if (folderOpen()) return 0;
        finishTitle(EndEdit::Blur);
        // The wheel scrolls down. With Shift, or when nothing is left to scroll down, it scrolls sideways.
        if ((GET_KEYSTATE_WPARAM(wp)&MK_SHIFT) || limit<=0) sideways=std::clamp(sideways-GET_WHEEL_DELTA_WPARAM(wp)*.8f,0.f,reach);
        else offset=std::clamp(offset-GET_WHEEL_DELTA_WPARAM(wp)*.8f,0.f,limit);
        if (dragging) preview(gesture->pointer);
        hover=focus={};redraw();return 0;
    case WM_MOUSEHWHEEL:
        // A tilting wheel or a touchpad: a positive turn goes to the right.
        if (finder || drawer || folderOpen()) return 0;
        finishTitle(EndEdit::Blur);
        sideways=std::clamp(sideways+GET_WHEEL_DELTA_WPARAM(wp)*.8f,0.f,reach);
        if (dragging) preview(gesture->pointer);
        hover=focus={};redraw();return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
        TrackMouseEvent(&track);
        if (finder) {
            const int item=finder->at(p);
            searchHover(item);
            SetCursor(LoadCursorW(nullptr,item>=0 || item==Search::clear?IDC_HAND:IDC_ARROW));
            return 0;
        }
        if (drawer) {
            const int item=drawer->at(p);
            treeHover(item);
            if (p.X>=drawer->panel.X) {
                invalidateHot(hover);hover={};
                SetCursor(LoadCursorW(nullptr,item>=0 || item==Tree::header?IDC_HAND:IDC_ARROW));
                return 0;
            }
        }
        if (folderOpen()) {folderMove(p,{w,m,wp,lp,0,{}});return 0;}
        if (!dragging && pressed.group>=0 && (fabs(p.X-down.X)>5 || fabs(p.Y-down.Y)>5)) {
            gesture=std::make_unique<Gesture>();
            gesture->pointer=down;
            invalidateHot(hover);
            dragging=true;
            hover=focus={};
            SetTimer(w,scrollTimer,65,nullptr);
        }
        auto h=at(p);
        if (!busy && !editing && !gesture && pressed.kind==Nothing) tileTip.track(h,{w,m,wp,lp,0,{}});
        if (dragging) preview(p);
        else setHover(h);
        SetCursor(LoadCursorW(nullptr,dragging?IDC_SIZEALL:h.kind==Nothing?IDC_ARROW:IDC_HAND));
        return 0;
    }
    case WM_TIMER:
        if (wp==fadeTimer && !fade.complete()) {
            const auto now=Clock::now();
            fade.advance(std::chrono::duration<double,std::milli>(now-lastFade).count());
            lastFade=now;
            updateFade();
            return 0;
        }
        if (wp==folderTimer && folderView) {folderTick();return 0;}
        if (wp==frameTimer && gesture) {
            invalidateMotion();
            if (gesture->progress()>=1.f) {
                if (dragging) {
                    KillTimer(w,frameTimer);
                    gesture->ticking=false;
                    gesture->from.advance(gesture->to,1.f);
                } else {finishAnimation();invalidateHot(hover);apply();}
            }
        }
        if (wp==scrollTimer && dragging) {
            auto pt=gesture->pointer;
            const bool lengthwise=pt.Y<head+10 || pt.Y>height-foot-10;
            const bool aside=reach>0 && (pt.X<rail+10 || pt.X>width-22);
            if (lengthwise || aside) {
                if (lengthwise) offset=std::clamp(offset+(pt.Y<head+10?-20.f:20.f),0.f,limit);
                if (aside) sideways=std::clamp(sideways+(pt.X<rail+10?-20.f:20.f),0.f,reach);
                preview(pt);
                redraw();
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (drawer) treeHover(Tree::outside);
        if (finder) searchHover(Search::outside);
        else {invalidateHot(hover);hover={};}
        return 0;
    case WM_LBUTTONDOWN:
        if (finder && !busy) {
            const int item=finder->at(p);
            if (item>=0) {
                finder->pressedId=finder->rows[item].id;
                SetCapture(w);
            } else if (item!=Search::inside) endSearch();
            return 0;
        }
        if (drawer && !busy && p.X>=drawer->panel.X) {
            const int item=drawer->at(p);
            if (item==Tree::outside) endTree();
            else if (item==Tree::header || item>=0) {
                drawer->pressedKey=item==Tree::header?L"!":drawer->rows[item].key;
                SetCapture(w);
            }
            return 0;
        }
        if (folderOpen()) {
            if (busy) return 0;
            finishTitle(EndEdit::Blur);
            if (!folderOpen()) return 0;
            if (!folderView->grid.card.Contains(p)) closeFolder();
            else if (const auto hit=folderAt(p);hit.kind!=Nothing) {
                folderView->pressed=hit;
                down=p;
                SetCapture(w);
            }
            return 0;
        }
        if (!busy) {
            finishTitle(EndEdit::Blur);
            interruptGesture();
            arrangeHits();
            invalidateHot(focus);
            pressed=at(p);down=p;focus={};
            if (pressed.kind!=Nothing) SetCapture(w);
        }
        return 0;
    case WM_LBUTTONUP: {
        if (finder) {
            const auto id=std::exchange(finder->pressedId,{});
            if (GetCapture()==w) ReleaseCapture();
            const int item=finder->at(p);
            if (item>=0 && !id.empty() && same(id,finder->rows[item].id)) run(finder->rows[item]);
            return 0;
        }
        if (drawer && !drawer->pressedKey.empty()) {
            const auto pressedKey=std::exchange(drawer->pressedKey,{});
            if (GetCapture()==w) ReleaseCapture();
            const int item=drawer->at(p);
            if ((item==Tree::header && pressedKey==L"!") || (item>=0 && pressedKey==drawer->rows[item].key))
                treeActivate(item);
            return 0;
        }
        if (folderOpen()) {folderRelease(p);return 0;}
        if (pressed.kind==Nothing) return 0;
        if (dragging) {
            preview(p);
            endGesture(true,true);
        } else {
            auto src=pressed,dest=at(p);
            pressed={};ReleaseCapture();
            if (src==dest && src.button==dest.button) click(src);
            apply();redraw();
        }
        return 0;
    }
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (finder) finder->pressedId.clear();
        if (drawer) drawer->pressedKey.clear();
        endLift(false);
        if (pressed.kind!=Nothing) endGesture(false,false);
        return 0;
    case WM_RBUTTONUP:
        if (finder) {resultMenu(finder->at(p),true);return 0;}
        if (drawer) {treeMenu(drawer->at(p),true);return 0;}
        if (folderOpen()) {
            finishTitle(EndEdit::Blur);
            if (!folderOpen()) return 0;
            if (folderView->pressed.kind!=Nothing) endLift(false);
            else if (!folderView->grid.card.Contains(p)) closeFolder();
            else if (const auto h=folderAt(p);h.kind==TileHit) gridMenu(h,true);
            return 0;
        }
        finishTitle(EndEdit::Blur);
        if (dragging) endGesture(false,true);
        else {interruptGesture();arrangeHits();gridMenu(at(p),true);}
        return 0;
    case openSettings:
        if (!busy && !quitting) {
            if (fade.open) hideMenu();
            showSettings();
        }
        return 0;
    case updateChanged: {
        const auto now=update::state();
        if (settings) showUpdate(settings);
        else if (now.step==update::Step::Available && now.automatic) announceUpdate(now.release);
        return 0;
    }
    case updateNotice:
        switch (LOWORD(lp)) {
        case NIN_BALLOONUSERCLICK: case NIN_SELECT: case NIN_KEYSELECT:
            endAnnouncement();
            if (!busy && !quitting) {
                if (fade.open) hideMenu();
                showSettings(true);
            }
            break;
        case NIN_BALLOONTIMEOUT: case NIN_BALLOONHIDE: endAnnouncement();break;
        default: break;
        }
        return 0;
    case toggleMenu:
        if (!customStart || busy || quitting) return 0;
        if (lp) {
            // Wait for Explorer to release focus before showing the grid.
            if (GetTickCount64()-static_cast<ULONGLONG>(lp)>500) return 0;
            if (wp) {
                pendingStart=dismissStart()?GetTickCount64():0;
                return 0;
            }
            if (!pendingStart || GetTickCount64()-std::exchange(pendingStart,0)>1000) return 0;
            trace(L"native-start");
            if (fade.open) focusMenu(true);
            else showMenu(true,0,true);
        } else {
            pendingStart=0;
            if (fade.open) hideMenu();
            else showMenu(true,wp);
        }
        return 0;
    case hookStatus:
        if (lp) {
            keyboardOK=wp!=0;
            trace(keyboardOK?L"win-ready":L"win-unavailable");
            forgetFrame();redraw();return 0;
        }
        if (buttonOK!=(wp!=0)) forgetFrame();
        buttonOK=wp!=0;
        trace(buttonOK?L"hook-ready":L"hook-unavailable");
        if (!busy && !finder && !drawer && !folderView && !gesture && !editing) follow();
        redraw();return 0;
    case sourceReady:
        if (auto done=Reading::Done;reading.compare_exchange_strong(done,Reading::Idle)) { ++readings;waiting=true;apply(); }
        return 0;
    case applyAsync:apply();return 0;
    case desktopChanged:
        awaitDesktopChange();
        followWallpaper();
        return 0;
    case launched: {
        auto it=activations.find(wp);
        if (it==activations.end()) return 0;
        auto& task=it->second;
        task.worker.join();
        auto name=task.name;
        bool ok=task.ok;
        activations.erase(it);
        trace(ok?L"launch-ok":L"launch-error");
        if (!ok) MessageBoxW(hwnd,tr(L"Windows could not start this app."),name.c_str(),MB_ICONWARNING);
        return 0;
    }
    case wallpaperReady:
        if (wallpaperThread.joinable()) {
            wallpaperThread.join();
            backdrop.reset();
            sharp=std::move(nextWallpaper);
            wallpaper=blurred(sharp,currentStyle().blur);
            if (reloadWallpaper) {reloadWallpaper=false;backgroundImage();}
            forgetFrame();redraw();
        }
        return 0;
    case iconsReady:
        if (iconThread.joinable()) {
            iconThread.join();
            if (gesture) {gesture->sprites.clear();gesture->hoveredTile.reset();}
            images.merge(decoded);decoded.clear();miniatures.clear();forgetFrame();
            if (folderOpen()) folderView->frame.reset();
            icons();redraw();
            trace(L"icons\t"+to_wstring(images.size()));
        }
        return 0;
    case WM_SYSCOMMAND:
        // The grid has no caption. Explicit WM_CLOSE still serves setup and deactivation.
        if ((wp&0xfff0u)==SC_CLOSE) return 0;
        break;
    case WM_CLOSE:
        if (!busy && !quitting) {
            quitting=true;
            if (IsWindowVisible(w)) hideMenu();
            else DestroyWindow(w);
        }
        return 0;
    case WM_DESTROY:
        if (settings) DestroyWindow(settings);
        endAnnouncement();
        drawer.reset();finder.reset();editing.reset();folderView.reset();dragging=false;finishAnimation();PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
}
int application(HINSTANCE instance, PCWSTR args) {
    const wstring options(args);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 2;
    // Restarted after an update, the copy that stands for sign-in follows its options alone.
    const bool packaged=update::packaged(),about=options.find(L"--about")!=wstring::npos,
               hidden=options.find(L"--hidden")!=wstring::npos || (packaged && !about && signin::started());
    HANDLE singleton=CreateMutexW(nullptr,FALSE,L"Local\\TileinStart.Menu");
    if (!singleton || GetLastError()==ERROR_ALREADY_EXISTS) {
        if (!hidden) {
            if (auto existing=FindWindowW(windowClass,nullptr)) {
                DWORD pid{};
                GetWindowThreadProcessId(existing,&pid);
                if (pid) AllowSetForegroundWindow(pid);
                PostMessageW(existing,openSettings,0,0);
            }
        }
        return 0;
    }
    PWSTR local=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))) return 3;
    directory=fs::path(local)/L"TileinStart";
    CoTaskMemFree(local);
    diagnostic=options.find(L"--diagnostic")!=wstring::npos;
    if (auto pos=options.find(L"--lab=");pos!=wstring::npos) {
        auto id=options.substr(pos+6,32);
        if (id.size()!=32 || id.find_first_not_of(L"0123456789abcdef")!=wstring::npos) return 8;
        directory/=L"Lab-"+id;
        lab=true;
    }
    storeFile=directory/L"layout.json";
    wchar_t program[MAX_PATH]{};
    GetModuleFileNameW(nullptr,program,ARRAYSIZE(program));
    // Files in the profile come last. They survive an update.
    language::load({fs::path(program).parent_path()/L"lang",directory/L"lang"});
    language::select({});
    try {
        fs::create_directories(directory);
        layout=Layout::load(storeFile);
        language::select(layout.style.language);
    } catch (...) {
        MessageBoxW(nullptr,(tr(L"The layout is inaccessible or invalid. The file was left untouched.")+(L"\n"+storeFile.wstring())).c_str(),L"Tile in Start",MB_ICONERROR);
        return 4;
    }
    installCrashLog(directory);
    GdiplusStartupInput input;
    ULONG_PTR token{};
    if (GdiplusStartup(&token,&input,nullptr)!=Ok) return 5;
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_STANDARD_CLASSES|ICC_BAR_CLASSES|ICC_TAB_CLASSES|ICC_UPDOWN_CLASS|ICC_LINK_CLASS};
    InitCommonControlsEx(&init);
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    if (lab) sceneRequest=RegisterWindowMessageW(L"TileinStart.Lab.Scene");
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    wc.lpfnWndProc=procedure;wc.lpszClassName=windowClass;
    if (!RegisterClassExW(&wc)) return 6;
    hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,windowClass,L"Tile in Start",WS_POPUP|WS_CLIPCHILDREN,
                         0,0,1,1,nullptr,nullptr,instance,nullptr);
    if (!hwnd) return 7;
    cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    readingWanted=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    watchDesktop();
    if (!lab) update::watch(hwnd,updateChanged);
    notifications::watch(hwnd,notificationsRead);
    players::watch(hwnd,playersRead);
    widgets::watch(hwnd,widgetsRead);
    if (packaged && !lab) adoptLogin();
    // Chosen in the setup program, which cannot turn on the startup task of a package itself.
    if (options.find(L"--sign-in")!=wstring::npos && !configureLogin(true)) sayNotRegistered();
    if (hidden || lab || startsAtLogin()) enableStart();
    if (lab && !hidden) showMenu(false);
    else if (!hidden || about) showSettings(about);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (msg.message==WM_SYSKEYDOWN && msg.wParam==VK_F4 && (HIWORD(msg.lParam)&KF_ALTDOWN)) continue;
        if (settings && IsDialogMessageW(settings,&msg)) continue;
        if (!fade.open && msg.message>=WM_KEYFIRST && msg.message<=WM_KEYLAST &&
            ((finder && msg.hwnd==finder->field) || (editing && msg.hwnd==editing->field))) continue;
        if (editing && msg.hwnd==editing->field && msg.message==WM_KEYDOWN && titleKey(msg.wParam)) continue;
        if (finder && msg.hwnd==finder->field) {
            if (msg.message==WM_KEYDOWN && searchKey(msg.wParam)) continue;
            if (msg.message==WM_MOUSEWHEEL) {searchWheel(GET_WHEEL_DELTA_WPARAM(msg.wParam));continue;}
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    SetEvent(cancel);
    update::stop();
    notifications::stop();
    players::stop();
    widgets::stop();
    unwatchDesktop();
    stopListening();
    for (auto& entry : activations) entry.second.worker.join();
    activations.clear();
    if (syncThread.joinable()) syncThread.join();
    if (settingsThread.joinable()) settingsThread.join();
    if (iconThread.joinable()) iconThread.join();
    if (wallpaperThread.joinable()) wallpaperThread.join();
    backdrop.reset();
    sharp.reset();wallpaper.reset();nextWallpaper.reset();
    CloseHandle(cancel);
    CloseHandle(readingWanted);
    images.clear();decoded.clear();miniatures.clear();heard.clear();tracks.clear();forgetFrame();releaseCaptionFont();
    GdiplusShutdown(token);
    trace(L"exit");
    RoUninitialize();
    CloseHandle(singleton);
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int) {
    return tis::application(instance,args);
}
