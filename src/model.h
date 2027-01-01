#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <set>
#include <filesystem>
#include <stdexcept>
#include <cstdint>

namespace tis {
using std::wstring;
using std::vector;
using std::size_t;
namespace fs = std::filesystem;
// Persistent layout values. Zero belonged to the old hover mode.
enum Labels : std::int8_t { UseGlobal=-1, Always=1, Never=2 };
// What a tile shows of the notifications of its application. UseGlobal follows the general setting.
enum Notifications : std::int8_t { NoNotifications, CountNotifications, ReadNotifications };
// How the menu comes and goes: it fades, it slides a short way from the taskbar, or both.
enum class Animation : std::int8_t { Fade, Slide, FadeAndSlide };
// Where a menu that does not fill the screen stands. The sides that are not held can be pulled:
// both of them where it is centred.
enum class Across : std::int8_t { Left, Center, Right, StartButton };
enum class Down : std::int8_t { Top, Center, Bottom };
struct Appearance {
    int columns=3, labels=Never, zoom=50; // At 100 the icon spans the whole tile.
    unsigned tint=0x100f12, tileColor=0xffffff;
    int shade=66, opacity=12;
    // Open folders. A negative opacity follows the menu tint.
    unsigned folderColor=0x100f12;
    int folderOpacity=-1;
    bool wallpaper=true;
    int blur=0; // Of the wallpaper or of the image behind the menu, 0 to 100. 0 shows it sharp.
    Animation animation=Animation::Fade;
    bool trim=false; // Trim the transparent margin of icons so their content fills the tile.
    bool replacePlate=false; // The tile colour replaces the background that a packaged app declares.
    // Whether the menu may scroll each way. Where it may not, the groups are laid out to fit.
    bool scrollVertical=true, scrollHorizontal=true;
    wstring image;
    wstring language; // Locale name. Empty follows Windows.
    bool updates=false; // Look for a new version once a week.
    int notifications=NoNotifications;
    bool playing=false; // The tile of a player shows what it plays.
    bool fullScreen=true;
    Across across=Across::StartButton;
    Down down=Down::Bottom;
};
constexpr int leastMenu=96; // Each way, before the scale of the screen: enough to catch the menu again.
// A position counts tile steps and inter-group spacing separately so that it
// survives changes in tile size, screen resolution and DPI.
struct GroupPosition {
    int cell=-1, rows=0, gutters=0, headers=0;
    bool operator==(const GroupPosition& other) const {
        return cell==other.cell && rows==other.rows && gutters==other.gutters && headers==other.headers;
    }
};
// A group inside a folder: the next tiles of the folder, in order.
// Every group has a name of its own, by which it is found and saved. Without a title, it has one
// that nobody can type: the spaces before a title are removed.
constexpr wchar_t noTitle[]=L" Untitled"; // A number may follow.
inline bool untitled(const wstring& name) {return name.empty() || name.rfind(noTitle,0)==0;}
struct Section {
    wstring name; // One section may have an empty name. It has no title.
    int count=0;
    GroupPosition position{};
};
struct App {
    wstring id, name, link;
};
constexpr wchar_t widgetPrefix[]=L"widget:"; // Then the identifier that Windows 11 gives the widget.
constexpr int largestWidget=2; // Widgets have up to three sizes: 0 is the small one and 1 the medium one.
struct Tile {
    App app;
    wstring title, image;
    int imageIndex=0; // Icon inside an EXE or DLL chosen as image, as in IconResource.
    unsigned color=0xffffff;
    int scale=0, x=0, y=0;
    // Places the tile spans in a group of the menu, each way. In a folder every tile takes one.
    int width=1, height=1;
    int labels=UseGlobal, opacity=-1, trim=UseGlobal; // trim: -1 follow global, 0 off, 1 on.
    int replacePlate=UseGlobal; // Same three values. Only matters while the tile follows the general colour.
    int notifications=UseGlobal; // A folder adds up those of its tiles: it has no choice of its own.
    int playing=UseGlobal; // Same three values as trim. A folder does not show what its tiles play.
    bool full=false; // Of a widget: all of it in the tile, rather than an icon that opens it.
    int opens=largestWidget; // The size that this icon opens.
    // While this tile is an open folder. A negative opacity follows the general setting.
    unsigned folderColor=0x100f12;
    int folderOpacity=-1;
    bool newRow=false; // In a folder, starts a row even if the previous one has room.
    int skip=0;        // In a group of the menu, empty places left before this tile.
    vector<Tile> children{}; // Two or more tiles. Folders are never nested.
    vector<Section> sections{}; // Empty while the folder is a single group without a title.
    bool folder() const {return !children.empty();}
    bool widget() const {return app.id.rfind(widgetPrefix,0)==0;}
    void tidy(); // Drops empty sections, and a last one that says nothing.
};
constexpr int largestSpan=3; // A tile spans up to this many places each way.
constexpr int narrowestWidget=2; // A full widget cannot be read on fewer places across.
// A tile as it is when it is added.
inline Tile newTile(const App& app) {
    Tile tile{app,app.name,{}};
    return tile;
}
// The places a tile takes from its own, in a group that is "across" places wide.
struct Span {
    int across=1, down=1;
};
inline Span spanOf(const Tile& tile,int across) {
    return {std::clamp(tile.width,1,std::min(across,largestSpan)),std::clamp(tile.height,1,largestSpan)};
}
// The zoom of an icon counts one place: at "single" the icon spans a tile of one place. A tile
// that spans several places may zoom that many times further, by the smaller of its two sides.
inline int zoomLimit(const Tile& tile,int single) {
    return single*std::clamp(std::min(tile.width,tile.height),1,largestSpan);
}
// Gives a tile its size. A zoom that the new size no longer allows comes down to the highest
// one it allows. Zero follows the general zoom and stays.
inline void resize(Tile& tile,Span size,int single) {
    tile.width=std::clamp(size.across,1,largestSpan);
    tile.height=std::clamp(size.down,1,largestSpan);
    tile.scale=std::min(tile.scale,zoomLimit(tile,single));
}
struct Fill {
    unsigned color=0;
    int opacity=0;
};
inline Fill folderFill(const Appearance& a) {
    return a.folderOpacity<0?Fill{a.tint,a.shade}:Fill{a.folderColor,a.folderOpacity};
}
inline Fill folderFill(const Appearance& a,const Tile& t) {
    return t.folderOpacity<0?folderFill(a):Fill{t.folderColor,t.folderOpacity};
}
struct Group {
    wstring name;
    vector<Tile> tiles;
    bool columnBreak=false;
    int column=-1; // Unassigned layouts retain automatic wrapping or legacy breaks.
    int gap=0;     // Empty single-row group slots above this group.
    GroupPosition position{};
};
// One tile of a Windows 10 Start group, or a folder of tiles, as Windows describes them.
// Positions and sizes count Windows cells: a medium tile is 2 by 2, a group 6 or 8 wide.
struct StartTile {
    App app;                 // Empty for a folder.
    wstring name;            // The name of a folder. May be empty.
    vector<StartTile> tiles; // The contents of a folder.
    int column=0, row=0, width=2, height=2;
};
struct StartGroup {
    wstring name;
    vector<StartTile> tiles;
    int column=-1, row=0; // Where Windows 10 shows the group, when it could be read.
};
struct Insensitive {
    bool operator()(const wstring&, const wstring&) const;
};
using Ids = std::set<wstring, Insensitive>;
bool same(const wstring&, const wstring&);
wstring expanded(const wstring&);
App resolveLink(const wstring& path, const vector<App>& catalog);
wstring readText(const fs::path& path);
struct Layout {
    Appearance style;
    vector<Group> groups;
    bool initialized = false;
    // The size of a menu that does not fill the screen, before the scale of the screen. 0: never chosen.
    int menuWidth=0, menuHeight=0;
    Ids previous;
    int index(const wstring& group) const;
    Tile* find(const wstring& id);
    bool add(size_t group, const App& app);
    void remove(size_t group,const wstring& appId);
    void eraseEmptyGroup(size_t group);
    bool sync(const vector<App>& apps, const Ids* knownUnpinned=nullptr);
    void move(size_t from, size_t i, size_t to, size_t before);
    const Tile* holder(const wstring& id) const;
    void merge(size_t from,size_t i,size_t to,size_t onto);
    Tile take(size_t group,size_t folder,size_t child);
    void dissolve(size_t group,size_t folder);
    // Appends Windows 10 groups: their folders, the order of their tiles and, where the
    // tiles allow it, the places they have in Windows.
    void adopt(const vector<StartGroup>& list);
    void save(const fs::path&) const;
    static Layout load(const fs::path&);
};
}
