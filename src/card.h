#pragma once
#include "platform.h"
#include <cstdint>
#include <set>

// The contents of a widget: an Adaptive Card, that is a template and the data that fill it, both
// in JSON (https://adaptivecards.io). Only what a card shows is read: its texts, its pictures and
// how they are laid out, with the page that a click opens. Its fields and its buttons are left
// out.
namespace tis::cards {
enum class Kind : std::uint8_t { Text, Picture, Stack, Row };
enum class Side : std::uint8_t { Start, Middle, End };
enum class Tint : std::uint8_t { Usual, Accent, Good, Warning, Attention };
enum class Width : std::uint8_t { Contents, Share, Fixed };
// Sizes count the units of a widget, which is 300 of them wide.
struct Element {
    Kind kind=Kind::Stack;
    float spacing=8;         // From the element before it.
    float least=0;           // The height it takes at least.
    bool line=false;         // Drawn between it and the element before it.
    bool grows=false;        // Takes the height that the others leave.
    bool framed=false;       // On a ground of its own.
    bool title=false;        // Names the widget: shown where the host has no header for it.
    Side across=Side::Start; // Where it stands in the width it is given.
    Side down=Side::Start;   // Where its contents stand in its height.
    Width sizing=Width::Share; // Of a column, in a row. "width" is then a share, or units.
    float width=0,height=0;  // Of a picture. Zero follows its proportions.
    vector<Element> children{};
    wstring link{};          // The page that a click on it opens.
    // A text.
    wstring text{};
    float size=14;
    bool bold=false,subtle=false,wraps=false;
    int lines=0;             // At the most. Zero sets no limit.
    Tint tint=Tint::Usual;
    // A picture.
    wstring address{};
    bool fills=false,round=false;
};
// Something to draw, once the card is laid out.
struct Shape {
    const Element* element=nullptr;
    Gdiplus::RectF area{};
    bool line=false; // The line before the element, not the element.
};
struct Card {
    Element body;
    float height=304;  // The height the widget is made for.
    bool light=false;  // Drawn on a light ground.
    std::map<wstring,Picture> pictures{}; // By their addresses.
    // The last layout, which the interface thread keeps for the size it was made for.
    mutable vector<Shape> shapes{};
    mutable Gdiplus::SizeF room{};
    mutable float scale=0;
};
// What a card can ask about the program that shows it.
struct Host {
    bool light=false; // The card stands on a light ground.
    int size=0;       // 0 to 2: small, medium or large.
};
// Throws when the template or the data cannot be read.
Element read(const wstring& pattern,const wstring& data,const Host& host);
std::set<wstring> addresses(const Element&); // Of its pictures.
wstring link(const Element&); // The first page it opens, itself or through what it holds. Empty for none.
// Its grounds and its pictures, its texts, or both.
void draw(Gdiplus::Graphics&,const Card&,const Gdiplus::RectF&,bool pictures=true,bool texts=true);
// What a card says, for a place where it has no room: its texts, a line for each. Those of a
// table, such as a name and its figure, share one.
using Line=vector<Element>;
vector<Line> summary(const Element&);
// As many of these lines as the place has room for, at this zoom.
void write(Gdiplus::Graphics&,const vector<Line>&,const Gdiplus::RectF&,float zoom,bool light,bool centered);
void releaseFonts(); // Before GDI+ stops.
}
