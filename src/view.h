#pragma once
#include "platform.h"

namespace tis {
using Gdiplus::Graphics;
using Gdiplus::RectF;
using Gdiplus::Color;
constexpr unsigned background=0x141923, panel=0x202935, ink=0xf5f7fb, dim=0xa7b6c8, accent=0x75e3ca;
void box(Graphics&, RectF, unsigned rgb, float radius=8, bool outline=false);
void label(Graphics&,const wstring&,RectF,float,unsigned rgb=ink,bool bold=false,bool center=false);
bool parseColor(const wstring&,unsigned&);
// At 100% the longest side of the icon spans the whole square tile. A lower zoom leaves a
// margin. The icon never extends past the tile.
constexpr int iconPercent=100, maxZoom=10000/iconPercent;
// The miniatures of a folder span more of the tile than a single icon.
constexpr int contentsPercent=72;
inline bool showsContents(const Tile& tile) {return tile.folder() && tile.image.empty();}
inline int zoomLimit(const Tile& tile) {return showsContents(tile)?10000/contentsPercent:maxZoom;}
int iconZoom(const Appearance&,const Tile&);
struct IconFit {
    float width,height; // fractions of the tile
    int maxX,maxY;      // offsets in half-percent steps
};
IconFit fitIcon(int zoom,unsigned width,unsigned height);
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
void drawTile(Graphics&,const Appearance&,const Tile&,const Picture&,RectF,bool hot=false,bool dimmed=false);
// A blurred copy of a picture, to stand behind the menu: level 1 to 100. It is smaller than the
// picture, the more so the stronger the blur, and is meant to be stretched when it is drawn.
// Level 0 gives the picture itself.
Picture blurred(const Picture& source,int level);
struct StyleActions {
    void (*preview)(const Appearance&);
    bool (*switchStart)();
    bool (*startsAtLogin)();
    void (*finish)(bool);
};
using PreviewTile=void(*)(const Tile&,const Picture&);
// The last picture shows the contents of a folder that has no image.
bool editTile(HWND,Tile&,const Appearance&,PreviewTile,const Picture& contents={});
HWND editAppearance(const Appearance&,bool active,const StyleActions&);
void centerEdit(HWND field);
}
