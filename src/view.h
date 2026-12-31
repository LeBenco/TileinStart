#pragma once
#include "platform.h"
#include "notifications.h"
#include "players.h"
#include "widgets.h"

namespace tis {
using Gdiplus::Graphics;
using Gdiplus::RectF;
using Gdiplus::Color;
constexpr unsigned background=0x141923, panel=0x202935, ink=0xf5f7fb, dim=0xa7b6c8, accent=0x75e3ca;
void box(Graphics&, RectF, unsigned rgb, float radius=8, bool outline=false);
// How to smooth text on an opaque ground: ClearType when Windows uses it, shades of grey otherwise.
Gdiplus::TextRenderingHint textSmoothing();
void label(Graphics&,const wstring&,RectF,float,unsigned rgb=ink,bool bold=false,bool center=false);
bool parseColor(const wstring&,unsigned&);
// At 100% the longest side of the icon spans a tile of one place. A lower zoom leaves a
// margin. A tile of several places may zoom further, until the icon spans its smaller side:
// the icon never extends past the tile.
constexpr int iconPercent=100, maxZoom=10000/iconPercent;
// The miniatures of a folder span more of the tile than a single icon.
constexpr int contentsPercent=72;
inline bool showsContents(const Tile& tile) {return tile.folder() && tile.image.empty();}
// The highest zoom of a tile of one place.
inline int singleZoom(const Tile& tile) {return showsContents(tile)?10000/contentsPercent:maxZoom;}
inline int zoomLimit(const Tile& tile) {return zoomLimit(tile,singleZoom(tile));}
int iconZoom(const Appearance&,const Tile&);
struct IconFit {
    float width,height; // fractions of the tile
    int maxX,maxY;      // offsets in half-percent steps
};
// The tile is given by its size on screen and the places it spans. One place by default.
IconFit fitIcon(int zoom,unsigned width,unsigned height,const Gdiplus::SizeF& tile={1,1},Span size={});
inline bool showsLabel(const Appearance& style,const Tile& tile) {
    const auto mode=tile.labels==UseGlobal?style.labels:tile.labels;
    return mode==Always && !tile.title.empty();
}
// Whether this tile's icon margin is trimmed, following the global default unless overridden.
inline bool iconTrim(const Appearance& style,const Tile& tile) {
    return tile.trim==UseGlobal?style.trim:tile.trim!=0;
}
// Whether the tile colour replaces the background that a packaged app declares.
inline bool replacesPlate(const Appearance& style,const Tile& tile) {
    return tile.replacePlate==UseGlobal?style.replacePlate:tile.replacePlate!=0;
}
inline int notificationMode(const Appearance& style,const Tile& tile) {
    return tile.notifications==UseGlobal?style.notifications:tile.notifications;
}
// Whether the tile of a player shows what it plays.
inline bool showsPlaying(const Appearance& style,const Tile& tile) {
    return tile.playing==UseGlobal?style.playing:tile.playing!=0;
}
// What a tile shows of its application: its notifications, and what it plays.
struct Notice {
    int count=0;
    unsigned color=0; // Behind their number.
    vector<notifications::Message> latest{}; // Three at most, the last one first. None when only their number is wanted.
    std::shared_ptr<const players::Track> track{}; // Nothing when it is not a player, or plays nothing.
    players::Button pointed=players::Button::None; // Under the mouse.
};
// Where that button stands on the tile of a player. Empty when the tile does not have it: a tile
// of one place across has none.
RectF playerButton(const players::Track&,const RectF& tile,Span size,players::Button);
// The widget that a tile shows. The height of the tile gives the size of the widget.
std::optional<widgets::Choice> widgetOf(const Appearance&,const Tile&,Span size);
// The contents of that widget, once Windows has given them. The tile shows its name without them.
std::shared_ptr<const cards::Card> cardOf(const Appearance&,const Tile&,Span size);
// "size" gives the places that the rectangle spans.
// A tile, everything but the text of its caption, or that text alone.
enum class TilePart : std::uint8_t { Whole, Ground, Caption };
void drawTile(Graphics&,const Appearance&,const Tile&,const Picture&,RectF,bool hot=false,bool dimmed=false,Span size={},TilePart part=TilePart::Whole,const Notice& notice={},const cards::Card* card=nullptr);
void releaseCaptionFont(); // Before GDI+ stops.
// A blurred copy of a picture, to stand behind the menu: level 1 to 100. It is smaller than the
// picture, the more so the stronger the blur, and is meant to be stretched when it is drawn.
// Level 0 gives the picture itself.
Picture blurred(const Picture& source,int level);
struct StyleActions {
    void (*preview)(const Appearance&);
    bool (*switchStart)();
    bool (*startsAtLogin)();
    void (*finish)(bool);
    void (*update)(); // Installs the new version that was found.
};
using PreviewTile=void(*)(const Tile&,const Picture&);
// The last picture shows the contents of a folder that has no image.
bool editTile(HWND,Tile&,const Appearance&,PreviewTile,const Picture& contents={});
HWND editAppearance(const Appearance&,bool active,const StyleActions&);
void showAbout(HWND settings);  // Selects the last tab of the settings.
void showUpdate(HWND settings); // Shows there how the search for a new version stands.
void showWidgets(HWND settings); // Shows there whether there are widgets to add.
void centerEdit(HWND field);
}
