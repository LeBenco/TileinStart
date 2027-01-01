#include "view.h"
#include "picker.h"
#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>
#include "menu.h"
#include "language.h"
#include "update.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <wil/com.h>
#include <wil/resource.h>

namespace tis {
using namespace Gdiplus;
namespace {
void refreshEditFrame(HWND field) {
    SetWindowPos(field,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
}
LONG editPadding(HWND field,LONG height) {
    const auto dc=CreateCompatibleDC(nullptr);
    if (!dc) return 0;
    const auto font=GetWindowFont(field);
    const auto previous=font?SelectObject(dc,font):nullptr;
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    if (previous) SelectObject(dc,previous);
    DeleteDC(dc);
    if (metrics.tmHeight<=0 || height<=metrics.tmHeight) return 0;
    const auto style=static_cast<DWORD>(GetWindowLongPtrW(field,GWL_STYLE));
    const auto lines=(style&ES_MULTILINE)?height/metrics.tmHeight:1L;
    // The framed dialog edits already inset the text inside their border.
    const auto extended=static_cast<DWORD>(GetWindowLongPtrW(field,GWL_EXSTYLE));
    const auto inset=(extended&WS_EX_CLIENTEDGE)?MulDiv(1,static_cast<int>(GetDpiForWindow(field)),96):0;
    return std::max(0L,(height-lines*metrics.tmHeight)/2-inset);
}
UINT insetEdit(HWND field,BOOL,NCCALCSIZE_PARAMS* bounds) {
    // Both forms of WM_NCCALCSIZE start with the proposed client rectangle.
    auto& area=bounds->rgrc[0];
    area.top+=editPadding(field,area.bottom-area.top);
    return 0;
}
constexpr UINT_PTR editFrameId=1;
LRESULT CALLBACK editFrame(HWND field,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(field,editFrame,editFrameId);
    const auto result=DefSubclassProc(field,msg,wp,lp);
    if (msg==WM_NCCALCSIZE && lp) {
        (void)HANDLE_WM_NCCALCSIZE(field,wp,lp,insetEdit);
    } else if (msg==WM_SETFONT) {
        refreshEditFrame(field);
    } else if (msg==WM_NCPAINT) {
        // Fill only the extra top inset. The original edit still owns its
        // border, selection, scrolling, text layout and caret.
        WINDOWINFO info{};
        info.cbSize=sizeof(info);
        if (GetWindowInfo(field,&info)) {
            const auto& outer=info.rcWindow;
            const auto& inner=info.rcClient;
            RECT gap{inner.left-outer.left,outer.bottom-inner.bottom,
                     inner.right-outer.left,inner.top-outer.top};
            if (gap.bottom>gap.top) {
                if (const auto dc=GetWindowDC(field)) {
                    const auto brush=FORWARD_WM_CTLCOLOREDIT(GetParent(field),dc,field,SendMessageW);
                    FillRect(dc,&gap,brush?brush:GetSysColorBrush(COLOR_WINDOW));
                    ReleaseDC(field,dc);
                }
            }
        }
    }
    return result;
}
}
void centerEdit(HWND field) {
    if (SetWindowSubclass(field,editFrame,editFrameId,0)) refreshEditFrame(field);
}

static Color rgb(unsigned c) { return Color(0xff000000|c); }
bool parseColor(const wstring& text,unsigned& result) {
    size_t i=!text.empty() && text.front()==L'#'?1:0;
    if (text.size()!=i+6) return false;
    unsigned color=0;
    for (;i<text.size();++i) {
        const auto c=text[i];
        color*=16;
        if (c>=L'0' && c<=L'9') color+=c-L'0';
        else if (c>=L'a' && c<=L'f') color+=c-L'a'+10;
        else if (c>=L'A' && c<=L'F') color+=c-L'A'+10;
        else return false;
    }
    result=color;
    return true;
}
void box(Graphics& g,RectF r,unsigned color,float radius,bool outline) {
    GraphicsPath path;
    float d=std::min({2*radius,r.Width,r.Height});
    if (d<1) path.AddRectangle(r);
    else {
        path.AddArc(r.X,r.Y,d,d,180,90);
        path.AddArc(r.GetRight()-d,r.Y,d,d,270,90);
        path.AddArc(r.GetRight()-d,r.GetBottom()-d,d,d,0,90);
        path.AddArc(r.X,r.GetBottom()-d,d,d,90,90);
        path.CloseFigure();
    }
    if (outline) { Pen pen(rgb(color),1.6f); g.DrawPath(&pen,&path); }
    else { SolidBrush brush(rgb(color)); g.FillPath(&brush,&path); }
}
TextRenderingHint textSmoothing() {
    BOOL smooth=FALSE;
    UINT type=0;
    const bool known=SystemParametersInfoW(SPI_GETFONTSMOOTHING,0,&smooth,0) && SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE,0,&type,0);
    return known && smooth && type==FE_FONTSMOOTHINGCLEARTYPE?TextRenderingHintClearTypeGridFit:TextRenderingHintAntiAliasGridFit;
}
void label(Graphics& g,const wstring& text,RectF r,float size,unsigned color,bool bold,bool center) {
    if (text.empty() || r.Width<=0) return;
    Font font(bold?L"Segoe UI Semibold":L"Segoe UI",size,FontStyleRegular,UnitPixel);
    SolidBrush brush(rgb(color));
    StringFormat format;
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetAlignment(center?StringAlignmentCenter:StringAlignmentNear);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    g.DrawString(text.c_str(),-1,&font,r,&format,&brush);
}
int iconZoom(const Appearance& style,const Tile& tile) {
    // The icon of a widget grows with its tile.
    const int usual=tile.widget()?style.zoom*std::min(tile.width,tile.height):style.zoom;
    const int zoom=std::min(tile.scale?tile.scale:usual,zoomLimit(tile));
    return showsContents(tile)?zoom*contentsPercent/iconPercent:zoom;
}
IconFit fitIcon(int zoom,unsigned width,unsigned height,const Gdiplus::SizeF& tile,Span size) {
    if (!width || !height) width=height=1;
    // The zoom counts one place of the tile, the smaller way when the places are not square.
    const double unit=std::min(tile.Width/static_cast<float>(size.across),tile.Height/static_cast<float>(size.down));
    const int limit=maxZoom*std::min(size.across,size.down);
    const double ratio=std::clamp(zoom,20,limit)*iconPercent/(10000.0*std::max(width,height));
    const double w=width*ratio*(unit/tile.Width),h=height*ratio*(unit/tile.Height);
    return {static_cast<float>(w),static_cast<float>(h),
            static_cast<int>(100*(1-w)),static_cast<int>(100*(1-h))};
}
// GDI+ prepares the letters again for each new font, which costs more than drawing them: the
// captions share one.
static std::unique_ptr<Font> captionFont;
void releaseCaptionFont() {
    captionFont.reset();
    cards::releaseFonts();
}
static const Font& tileFont() {
    if (!captionFont) captionFont=std::make_unique<Font>(L"Segoe UI",12.f,FontStyleRegular,UnitPixel);
    return *captionFont;
}
static void tileCaption(Graphics& g,const wstring& title,float imageBottom,RectF tile,unsigned color,TilePart part) {
    const auto& font=tileFont();
    StringFormat format;
    format.SetFormatFlags(StringFormatFlagsLineLimit);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    const float height=std::min(tile.Height-5,3*font.GetHeight(&g)+1);
    RectF area(tile.X+7,tile.GetBottom()-height-4,tile.Width-12,height);
    RectF measured;
    g.MeasureString(title.c_str(),-1,&font,area,&format,&measured);
    const float band=std::max(23.f,measured.Height+6);
    if (imageBottom>tile.GetBottom()-band) {
        SolidBrush shade(Color(150,0,0,0));
        if (part!=TilePart::Caption) g.FillRectangle(&shade,RectF(tile.X,tile.GetBottom()-band,tile.Width,band));
        color=0xffffff;
    }
    if (part==TilePart::Ground) return;
    format.SetLineAlignment(StringAlignmentFar);
    SolidBrush brush(rgb(color));
    g.DrawString(title.c_str(),-1,&font,area,&format,&brush);
}
// The number of notifications, in a disc at the top right that widens with it.
static wstring badgeText(int count) {return count>99?L"99+":std::to_wstring(count);}
static RectF badgeArea(int count,const RectF& tile) {
    const float width=13+7*static_cast<float>(badgeText(count).size());
    return {tile.GetRight()-6-width,tile.Y+6,width,20};
}
static void drawBadge(Graphics& g,const Notice& notice,const RectF& tile) {
    const auto area=badgeArea(notice.count,tile);
    const auto color=rgb(notice.color);
    box(g,area,notice.color,area.Height/2);
    label(g,badgeText(notice.count),area,12,color.GetR()*299+color.GetG()*587+color.GetB()*114>156000?0x11151c:0xffffff,true,true);
}
// A title on one line, then a text on two lines at most, as far as the area has room for them.
// Gives where they end.
static float drawWords(Graphics& g,const wstring& title,const wstring& body,const RectF& area,unsigned color,bool draw) {
    const auto& font=tileFont();
    const float line=font.GetHeight(&g);
    const auto lines=static_cast<float>(body.empty()?0:std::clamp(static_cast<int>((area.Height-line)/line),0,2));
    if (draw) {
        label(g,title,{area.X,area.Y,area.Width,line+1},12,color,true);
        StringFormat format;
        format.SetFormatFlags(StringFormatFlagsLineLimit);
        format.SetTrimming(StringTrimmingEllipsisWord);
        SolidBrush brush(rgb(color));
        if (lines>0) g.DrawString(body.c_str(),-1,&font,{area.X,area.Y+line,area.Width,lines*line+1},&format,&brush);
    }
    return area.Y+line*(1+lines);
}
// The background of a tile. A packaged app keeps the one it declares, unless the user chose a
// colour for the tile or asked for the general colour instead.
static Fill groundOf(const Appearance& a,const Tile& t) {
    unsigned plate=0;
    if (t.opacity<0 && !replacesPlate(a,t) && appPlate(t.app,plate)) return {plate,100};
    return t.opacity<0?Fill{a.tileColor,a.opacity}:Fill{t.color,t.opacity};
}
// Whether what is written on it has to be dark.
static bool isLight(const Fill& ground) {
    const auto c=rgb(ground.color);
    return ground.opacity>60 && c.GetR()*299+c.GetG()*587+c.GetB()*114>156000;
}
// Every size of a widget is as wide, so that a larger one does not show it larger but says more.
// A tile takes the one that says the most among those that it shows the largest.
static int widgetSize(Span tile) {
    const auto scale=[&](int size) {
        return std::min(static_cast<float>(tile.across*128-4)/widgets::width,static_cast<float>(tile.down*128-4)/widgets::heights.at(size));
    };
    int size=static_cast<int>(widgets::heights.size())-1;
    while (size && scale(size)<.95f*scale(0)) --size;
    return size;
}
// Microsoft's weather widget, whose tile says what its card says.
static bool isWeather(const Tile& t) {
    constexpr std::wstring_view name=L"!!WeatherWidget";
    return t.app.id.size()>=name.size() && t.app.id.compare(t.app.id.size()-name.size(),name.size(),name)==0;
}
std::optional<widgets::Choice> widgetOf(const Appearance& a,const Tile& t,Span size) {
    if (!t.widget()) return {};
    auto id=t.app.id.substr(wcslen(widgetPrefix));
    if (t.full) return widgets::Choice{std::move(id),widgetSize(size),isLight(groundOf(a,t))};
    // It opens on the ground of an open folder. A tile that says more than its icon takes its lines
    // from the largest size, which says the most.
    const bool alone=size.across==size.down && (size.across==1 || !isWeather(t));
    return widgets::Choice{std::move(id),alone?t.opens:largestWidget,isLight(folderFill(a))};
}
std::shared_ptr<const cards::Card> cardOf(const Appearance& a,const Tile& t,Span size) {
    const auto choice=widgetOf(a,t,size);
    return choice?widgets::card(*choice):nullptr;
}
// A part of a picture, over the whole area.
static void drawPicture(Graphics& g,Bitmap& image,const RectF& area,const RectF& part) {
    const auto state=g.Save();
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    ImageAttributes edges;
    edges.SetWrapMode(WrapModeTileFlipXY);
    g.DrawImage(&image,area,part.X,part.Y,part.Width,part.Height,UnitPixel,&edges);
    g.Restore(state);
}
static RectF whole(Bitmap& image) {return {0,0,static_cast<float>(image.GetWidth()),static_cast<float>(image.GetHeight())};}
// The icon of a tile, or the first letter of its name.
static void drawIcon(Graphics& g,const Tile& t,const Picture& image,const RectF& area,unsigned text) {
    if (image && image->GetWidth() && image->GetHeight()) drawPicture(g,*image,area,whole(*image));
    else label(g,t.app.name.substr(0,1),area,area.Width*.59f,text,true,true);
}
// Where the icon stands in a tile, or in a part of it that spans these places.
static RectF iconArea(const Appearance& a,const Tile& t,const Picture& image,const RectF& r,Span size) {
    const auto fit=fitIcon(iconZoom(a,t),image?image->GetWidth():0,image?image->GetHeight():0,{r.Width,r.Height},size);
    const float w=r.Width*fit.width,h=r.Height*fit.height;
    const float x=r.X+r.Width*(.5f+static_cast<float>(std::clamp(t.x,-fit.maxX,fit.maxX))*.005f);
    const float y=r.Y+r.Height*(.5f+static_cast<float>(std::clamp(t.y,-fit.maxY,fit.maxY))*.005f);
    return {x-w/2,y-h/2,w,h};
}
// The same icon around this point, its longest side reduced to that length.
static RectF smallIcon(const RectF& icon,const PointF& middle,float side) {
    const float reduced=side/std::max(icon.Width,icon.Height),w=icon.Width*reduced,h=icon.Height*reduced;
    return {middle.X-w/2,middle.Y-h/2,w,h};
}
// The icon of a tile, with its caption and the last message.
static void drawFace(Graphics& g,const Appearance& a,const Tile& t,const Picture& image,const RectF& r,Span size,TilePart part,const Notice& notice,unsigned text) {
    auto icon=iconArea(a,t,image,r,size);
    // The icon makes room for the message: it goes to the bottom left, with the caption beside it.
    const bool message=size.across>1 && !notice.latest.empty();
    const float side=std::min(r.Width,r.Height)*.23f,middle=r.GetBottom()-8-side/2;
    if (message) icon=smallIcon(icon,{r.X+8+side/2,middle},side);
    if (part!=TilePart::Caption) drawIcon(g,t,image,icon,text);
    if (message) {
        const auto& last=notice.latest.front();
        const RectF area(r.X+7,r.Y+7,badgeArea(notice.count,r).X-4-(r.X+7),middle-side/2-4-(r.Y+7));
        const float end=drawWords(g,last.title,last.body,area,text,part!=TilePart::Ground);
        // One line of caption stands level with the middle of the icon.
        if (showsLabel(a,t)) tileCaption(g,t.title,r.Y,{r.X+side+8,end,r.Width-side-8,middle+12-end},text,part);
    } else if (showsLabel(a,t)) tileCaption(g,t.title,icon.GetBottom(),r,text,part);
}
// The weather of now, as the card of Microsoft gives it: the picture of the sky comes before a
// large figure, then what it is like in words.
struct Weather {
    Picture sky{};
    wstring degrees{};
    vector<cards::Line> words{};
};
static const cards::Element* firstPicture(const cards::Element& element) {
    if (element.kind==cards::Kind::Picture) return &element;
    for (const auto& child:element.children) if (const auto* inside=firstPicture(child)) return inside;
    return nullptr;
}
static std::optional<Weather> weatherOf(const Tile& t,const cards::Card& card,const vector<cards::Line>& lines,const vector<cards::Line>& town) {
    if (!isWeather(t)) return {};
    const auto* sky=firstPicture(card.body);
    const auto picture=sky?card.pictures.find(sky->address):card.pictures.end();
    auto at=std::find_if(lines.begin(),lines.end(),[](const auto& line) {return line.front().size>=28;});
    if (picture==card.pictures.end() || !picture->second || at==lines.end()) return {};
    Weather now{picture->second,at->front().text+L"°"};
    // The unit, if it stands apart, is the one of the region. A warning can follow it on the same line.
    for (const auto& also:*at) if (&also!=&at->front() && also.text.front()!=L'°') now.words.push_back({also});
    ++at;
    if (at!=lines.end() && at->front().text.front()==L'°') ++at;
    for (int i=0;i<2 && at!=lines.end() && at->size()==1;++i,++at) now.words.push_back(*at);
    now.words.insert(now.words.end(),town.begin(),town.end());
    return now;
}
// The days to come end the large card: a row of them, each with its name, its sky and its degrees.
static const cards::Element* daysOf(const cards::Element& element) {
    for (auto child=element.children.rbegin();child!=element.children.rend();++child) if (const auto* inside=daysOf(*child)) return inside;
    return element.kind==cards::Kind::Row && element.children.size()>2 &&
        std::all_of(element.children.begin(),element.children.end(),[](const auto& day) {return firstPicture(day)!=nullptr;})?&element:nullptr;
}
static void drawDays(Graphics& g,const cards::Card& card,const cards::Element& days,const RectF& r,TilePart part,bool light) {
    const float zoom=std::min(1.f,r.Height/100),sky=32*zoom,line=20*zoom; // The places of a small screen are smaller.
    const auto count=std::min(days.children.size(),static_cast<size_t>(r.Width/(60*zoom)));
    const float across=(r.Width-10)/static_cast<float>(count),top=r.Y+(r.Height-sky-3*line)/2;
    for (size_t i=0;i<count;++i) {
        const auto lines=cards::summary(days.children[i]);
        const float x=r.X+5+across*static_cast<float>(i);
        const auto picture=card.pictures.find(firstPicture(days.children[i])->address);
        if (part!=TilePart::Caption && picture!=card.pictures.end() && picture->second) {
            auto& image=*picture->second;
            const float w=static_cast<float>(image.GetWidth()),h=static_cast<float>(image.GetHeight()),ratio=sky/std::max(w,h);
            drawPicture(g,image,{x+(across-w*ratio)/2,top+line+(sky-h*ratio)/2,w*ratio,h*ratio},whole(image));
        }
        if (part!=TilePart::Ground) for (size_t j=0;j<std::min<size_t>(lines.size(),3);++j)
            cards::write(g,{lines[j]},{x,top+line*static_cast<float>(j)+(j>0?sky:0),across,line},zoom,light,true);
    }
}
// The icon of a widget, as large as its tile allows the smaller way. In a longer tile, what the
// widget has to say takes the rest.
static void drawSummary(Graphics& g,const Appearance& a,const Tile& t,const Picture& image,const RectF& r,Span size,TilePart part,const cards::Card* card,unsigned text) {
    auto lines=card?cards::summary(card->body):vector<cards::Line>();
    // The icon already tells which widget it is, so its title leaves the place to what it says.
    const auto titles=std::stable_partition(lines.begin(),lines.end(),[](const auto& line) {return !line.front().title;});
    const vector<cards::Line> title(titles,lines.end());
    if (titles!=lines.begin()) lines.erase(titles,lines.end());
    const auto weather=card?weatherOf(t,*card,lines,title):std::nullopt;
    const bool sky=weather && t.image.empty(); // Its user may prefer another picture.
    const auto& shown=sky?weather->sky:image;
    const int places=std::min(size.across,size.down);
    const bool wide=size.across>size.down,tall=size.down>size.across;
    auto icon=iconArea(a,t,shown,{r.X,r.Y,wide?r.Height:r.Width,tall?r.Width:r.Height},{places,places});
    // Nearer to the edge, it leaves more room to the text.
    if (wide) icon.X=r.X+(icon.X-r.X)*.6f;
    const float high=icon.Height;
    if (sky) {
        // This picture only comes in a small size: it stays sharp, and what goes with it grows.
        Matrix scale;
        float drawn[6]{};
        g.GetTransform(&scale);
        scale.GetElements(drawn);
        const float most=static_cast<float>(std::max(shown->GetWidth(),shown->GetHeight()))/drawn[0];
        if (most<std::max(icon.Width,icon.Height)) icon=smallIcon(icon,{icon.X+icon.Width/2,icon.Y+icon.Height/2},most);
    }
    const auto figure=[&](float height) {
        cards::Element degrees;
        degrees.kind=cards::Kind::Text;
        degrees.text=weather->degrees;
        degrees.size=std::round(height);
        degrees.bold=true;
        return degrees;
    };
    const bool light=text!=0xffffff;
    // The text grows with the icon, but less: a larger tile also says more.
    const float zoom=1+.35f*static_cast<float>(places-1);
    if (!wide && !tall) {
        const bool words=weather && places>1 && !weather->words.empty();
        if (weather) {
            // Both side by side, in the middle of the tile, or above what else a large one says.
            if (words) icon.Y-=r.Height*.14f;
            const float gap=high*.06f,height=high*.5f,across=height*(.56f*static_cast<float>(weather->degrees.size())-.16f);
            const float fit=std::min(1.f,(r.Width-12)/(icon.Width+gap+across));
            icon={icon.X+icon.Width/2-(icon.Width+gap+across)*fit/2,icon.Y+icon.Height*(1-fit)/2,icon.Width*fit,icon.Height*fit};
            const float line=height*fit*1.4f;
            if (part!=TilePart::Ground) cards::write(g,{{figure(height*fit)}},{icon.GetRight()+gap*fit,icon.Y+(icon.Height-line)/2,r.GetRight()-icon.GetRight()-gap*fit,line},1,light,false);
        }
        if (part!=TilePart::Caption) drawIcon(g,t,shown,icon,text);
        if (words) {
            const float from=icon.Y+(icon.Height+high*.7f)/2+4*zoom;
            if (part!=TilePart::Ground) cards::write(g,weather->words,{r.X+9,from,r.Width-18,r.GetBottom()-8-from},zoom,light,true);
        } else if (showsLabel(a,t)) tileCaption(g,t.title,icon.GetBottom(),r,text,part);
        return;
    }
    if (part!=TilePart::Caption) drawIcon(g,t,shown,icon,text);
    if (part==TilePart::Ground) return;
    if (weather) {
        lines={{figure(32)}};
        lines.insert(lines.end(),weather->words.begin(),weather->words.end());
    } else if (lines.empty()) {
        cards::Element name;
        name.kind=cards::Kind::Text;
        name.text=t.app.name;
        name.bold=true;
        lines={{name}};
    }
    const float from=wide?icon.GetRight()+10*zoom:icon.GetBottom()+6*zoom;
    cards::write(g,lines,wide?RectF(from,r.Y+8,r.GetRight()-9-from,r.Height-16):RectF(r.X+9,from,r.Width-18,r.GetBottom()-8-from),zoom,light,tall);
}
static void drawWidget(Graphics& g,const Appearance& a,const Tile& t,const Picture& image,const RectF& r,Span size,TilePart part,const cards::Card* card,unsigned text) {
    const auto* days=card && isWeather(t) && std::min(size.across,size.down)>1 && size.across*size.down>4?daysOf(card->body):nullptr;
    if (!days) {
        drawSummary(g,a,t,image,r,size,part,card,text);
        return;
    }
    // They take the last places of a large tile. The others are those of a tile less high.
    auto shorter=t;
    shorter.height=--size.down;
    const float high=r.Height*static_cast<float>(size.down)/static_cast<float>(size.down+1);
    drawSummary(g,a,shorter,image,{r.X,r.Y,r.Width,high},size,part,card,text);
    drawDays(g,*card,*days,{r.X,r.Y+high,r.Width,r.Height-high},part,text!=0xffffff);
}
RectF playerButton(const players::Track& track,const RectF& tile,Span size,players::Button button) {
    const bool next=button==players::Button::Next;
    if (size.across<2 || !(next?track.skips:button==players::Button::Toggle && track.toggles)) return {};
    constexpr float side=32;
    return {tile.GetRight()-6-side*(!next && track.skips?2.f:1.f),tile.GetBottom()-6-side,side,side};
}
// A tile whose application plays something. The cover takes the place of the icon, which goes to
// its corner. It stands on the left of a tile wider than high, with the words beside it, and
// fills any other, with the words over its bottom. A tile of one place across has no words: its
// tooltip gives them.
static void drawTrack(Graphics& g,const Appearance& a,const Tile& t,const Picture& image,const RectF& r,Span size,TilePart part,const Notice& notice,unsigned text) {
    using players::Button;
    const auto& track=*notice.track;
    const bool ground=part!=TilePart::Caption,beside=size.across>size.down,wide=size.across>1;
    const RectF area=beside?RectF(r.X,r.Y,r.Height,r.Height):r;
    const auto icon=iconArea(a,t,image,area,beside?Span{size.down,size.down}:size);
    if (ground && track.cover) {
        // The middle of the cover, over the whole area.
        auto shown=whole(*track.cover);
        const float scale=std::max(area.Width/shown.Width,area.Height/shown.Height);
        shown.Inflate((area.Width/scale-shown.Width)/2,(area.Height/scale-shown.Height)/2);
        drawPicture(g,*track.cover,area,shown);
        constexpr float side=26;
        SolidBrush shade(Color(150,0,0,0));
        g.FillRectangle(&shade,RectF(r.X,r.Y,side+8,side+8));
        drawIcon(g,t,image,smallIcon(icon,{r.X+4+side/2,r.Y+4+side/2},side),0xffffff);
    } else if (ground) drawIcon(g,t,image,icon,text);
    if (!wide) {
        if (showsLabel(a,t)) tileCaption(g,t.title,track.cover?r.GetBottom():icon.GetBottom(),r,text,part);
        return;
    }
    RectF words(area.GetRight()+8,r.Y+7,r.GetRight()-8,r.GetBottom()-6);
    if (beside) {
        words.Width=(notice.count>0?badgeArea(notice.count,r).X-4:r.GetRight()-8)-words.X;
        words.Height=(track.toggles || track.skips?playerButton(track,r,size,track.skips?Button::Next:Button::Toggle).Y:r.GetBottom()-6)-words.Y;
    } else {
        constexpr float band=44;
        SolidBrush shade(Color(150,0,0,0));
        if (ground) g.FillRectangle(&shade,RectF(r.X,r.GetBottom()-band,r.Width,band));
        text=0xffffff;
        const auto first=playerButton(track,r,size,track.toggles?Button::Toggle:Button::Next);
        words={r.X+8,r.GetBottom()-band+5,(first.IsEmptyArea()?r.GetRight()-8:first.X-4)-(r.X+8),band-8};
    }
    drawWords(g,track.title,track.artist,words,text,part!=TilePart::Ground);
    if (!ground) return;
    const Font glyphs(L"Segoe MDL2 Assets",16,FontStyleRegular,UnitPixel);
    StringFormat format;
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    const auto color=rgb(text);
    for (const auto button:{Button::Toggle,Button::Next}) {
        const auto place=playerButton(track,r,size,button);
        if (place.IsEmptyArea()) continue;
        if (notice.pointed==button) {
            SolidBrush light(Color(60,color.GetR(),color.GetG(),color.GetB()));
            g.FillEllipse(&light,place);
        }
        SolidBrush brush(color);
        g.DrawString(button==Button::Next?L"\xE893":track.playing?L"\xE769":L"\xE768",1,&glyphs,place,&format,&brush);
    }
}
void drawTile(Graphics& g,const Appearance& a,const Tile& t,const Picture& image,RectF r,bool hot,bool dimmed,Span size,TilePart part,const Notice& notice,const cards::Card* card) {
    const bool ground=part!=TilePart::Caption;
    auto state=g.Save();
    g.SetClip(r,CombineModeIntersect);
    const auto back=groundOf(a,t);
    auto c=rgb(back.color);
    SolidBrush fill(Color((BYTE)(back.opacity*255/100),c.GetR(),c.GetG(),c.GetB()));
    if (ground) g.FillRectangle(&fill,r);
    if (ground && hot) {SolidBrush light(Color(22,255,255,255));g.FillRectangle(&light,r);}
    const unsigned text=isLight(back)?0x11151c:0xffffff;
    if (t.widget() && !t.full) drawWidget(g,a,t,image,r,size,part,card,text);
    else if (card) cards::draw(g,*card,r,ground,part!=TilePart::Ground);
    else if (notice.track) drawTrack(g,a,t,image,r,size,part,notice,text);
    else if (!t.widget()) drawFace(g,a,t,image,r,size,part,notice,text);
    else if (part!=TilePart::Ground) label(g,t.app.name,{r.X+7,r.Y,r.Width-14,r.Height},14,text,false,true);
    if (ground && notice.count>0) drawBadge(g,notice,r);
    if (ground && dimmed) { SolidBrush veil(Color(100,0,0,0)); g.FillRectangle(&veil,r); }
    g.Restore(state);
    if (ground && hot) box(g,r,0xeeeeee,0,true);
}

// The picture is first reduced: a blur hides what the reduction loses, and the work no longer
// depends on the size of the picture. Three averages over a few neighbours then come close to
// a true, bell-shaped blur. At level 100 each point spreads over about a twelfth of the larger
// side. Past an edge the last point repeats, so that the edges keep their colour.
Picture blurred(const Picture& source,int level) {
    if (!source || level<=0) return source;
    const int w=static_cast<int>(source->GetWidth()),h=static_cast<int>(source->GetHeight());
    if (w<=0 || h<=0) return source;
    const double longest=std::max(w,h);
    const double wanted=std::min(level,100)*.0004*longest; // Spread of a point, in points of the picture.
    // Three averages over nine points spread a point by the square root of 20: a stronger blur
    // works on a smaller picture.
    const double reduction=std::max({1.,longest/800,wanted/std::sqrt(20.)});
    // A weaker one averages over 2*reach+1 points, the next one on each side counting for a part
    // ("fringe", in 256ths), so that each step of the level changes the spread. "variance" is
    // that of one average, in points of the reduced picture.
    const double variance=wanted*wanted/(reduction*reduction)/3;
    int reach=0;
    while (reach<4 && (reach+1)*(reach+2)<=variance*3) ++reach;
    const int fringe=reach<4?static_cast<int>(std::lround(std::clamp((2*reach+1)*(variance-reach*(reach+1)/3.)/(2*((reach+1.)*(reach+1.)-variance)),0.,1.)*256)):0;
    const int rw=std::max(1,static_cast<int>(std::lround(w/reduction))),rh=std::max(1,static_cast<int>(std::lround(h/reduction)));
    auto result=std::make_shared<Bitmap>(rw,rh,PixelFormat32bppPARGB);
    {
        Graphics g(result.get());
        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        if (g.DrawImage(source.get(),Rect(0,0,rw,rh),0,0,w,h,UnitPixel,&edges)!=Ok) return source;
    }
    BitmapData data{};
    const Rect all(0,0,rw,rh);
    if (result->LockBits(&all,static_cast<UINT>(ImageLockModeRead)|static_cast<UINT>(ImageLockModeWrite),PixelFormat32bppPARGB,&data)!=Ok) return source;
    std::vector<BYTE> line(static_cast<size_t>(std::max(rw,rh))*4);
    // One average along a run of points, each of four bytes: a row, or a column.
    struct Run {
        BYTE* first;
        int count;
        ptrdiff_t step; // Bytes from a point to the next.
    };
    const auto average=[&line,reach,fringe](const Run& run) {
        const auto [first,count,step]=run;
        for (int i=0;i<count;++i) memcpy(&line[static_cast<size_t>(i)*4],first+i*step,4);
        const auto at=[&line,count](int i,int channel) {return static_cast<int>(line[static_cast<size_t>(std::clamp(i,0,count-1))*4+static_cast<size_t>(channel)]);};
        const int points=2*reach+1,weight=points*256+2*fringe;
        for (int channel=0;channel<4;++channel) {
            int sum=0;
            for (int k=-reach;k<=reach;++k) sum+=at(k,channel);
            for (int i=0;i<count;++i) {
                const int total=sum*256+fringe*(at(i-reach-1,channel)+at(i+reach+1,channel));
                first[i*step+channel]=static_cast<BYTE>((total+weight/2)/weight);
                sum+=at(i+reach+1,channel)-at(i-reach,channel);
            }
        }
    };
    auto* const pixels=static_cast<BYTE*>(data.Scan0);
    for (int pass=0;pass<3;++pass) {
        for (int y=0;y<rh;++y) average({pixels+static_cast<ptrdiff_t>(y)*data.Stride,rw,4});
        for (int x=0;x<rw;++x) average({pixels+static_cast<ptrdiff_t>(x)*4,rh,data.Stride});
    }
    result->UnlockBits(&data);
    return result;
}

namespace {
wstring field(HWND h,int id) {
    auto item=GetDlgItem(h,id);
    wstring text(GetWindowTextLengthW(item)+1,0);
    text.resize(GetWindowTextW(item,text.data(),(int)text.size()));
    return text;
}
wstring browseImage(HWND h) {
    wchar_t file[32768]{};
    OPENFILENAMEW p{sizeof(p)};
    p.hwndOwner=h;
    p.lpstrFile=file; p.nMaxFile=ARRAYSIZE(file);
    // Pairs of null-terminated strings, closed by an empty one.
    wstring filters;
    const auto add=[&](const wstring& name,PCWSTR pattern) {
        filters+=name;
        filters.push_back(0);
        filters+=pattern;
        filters.push_back(0);
    };
    add(tr(L"Icons")+wstring(L" (*.ico)"),L"*.ico");
    add(tr(L"Pictures")+wstring(L" (*.png, *.jpg, *.jpeg, *.bmp, *.gif)"),L"*.png;*.jpg;*.jpeg;*.bmp;*.gif");
    add(tr(L"Icons and pictures"),L"*.ico;*.png;*.jpg;*.jpeg;*.bmp;*.gif");
    p.lpstrFilter=filters.c_str();
    p.nFilterIndex=3;
    p.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_NODEREFERENCELINKS;
    return GetOpenFileNameW(&p)?file:L"";
}
bool pick(HWND h,unsigned& color) {
    static COLORREF custom[16]{};
    CHOOSECOLORW cc{sizeof(cc)};
    cc.hwndOwner=h; cc.lpCustColors=custom;
    cc.Flags=CC_FULLOPEN|CC_RGBINIT;
    cc.rgbResult=rgb(color).ToCOLORREF();
    if (!ChooseColorW(&cc)) return false;
    color=Color::MakeARGB(0,GetRValue(cc.rgbResult),GetGValue(cc.rgbResult),GetBValue(cc.rgbResult));
    return true;
}
void slider(HWND h,int id,int value,int low=0,int high=100) {
    SendDlgItemMessageW(h,id,TBM_SETRANGE,TRUE,MAKELONG(low,high));
    SendDlgItemMessageW(h,id,TBM_SETPOS,TRUE,value);
}
int value(HWND h,int id) {return (int)SendDlgItemMessageW(h,id,TBM_GETPOS,0,0);}
// The templates are in French, like every source text.
BOOL CALLBACK translateWindow(HWND window,LPARAM) {
    wchar_t text[128]{};
    if (GetWindowTextW(window,text,ARRAYSIZE(text))) SetWindowTextW(window,tr(text));
    return TRUE;
}
void translate(HWND dialog) {
    translateWindow(dialog,0);
    EnumChildWindows(dialog,translateWindow,0);
}
int sliderId(LPARAM control) {
    return GetDlgCtrlID(reinterpret_cast<HWND>(control));
}
const DRAWITEMSTRUCT* drawItem(LPARAM item) {
    return reinterpret_cast<const DRAWITEMSTRUCT*>(item);
}
void fillModes(HWND cb,int mode,bool inherit,const vector<std::pair<PCWSTR,int>>& choices) {
    ComboBox_ResetContent(cb);
    auto add=[&](PCWSTR text,int value) {
        const int index=ComboBox_AddString(cb,text);
        ComboBox_SetItemData(cb,index,value);
        if (mode==value) ComboBox_SetCurSel(cb,index);
    };
    if (inherit) add(tr(L"General setting"),UseGlobal);
    for (const auto& [text,value]:choices) add(text,value);
}
void modes(HWND h,int mode,bool inherit) {
    fillModes(GetDlgItem(h,VISIBILITY),mode,inherit,{{tr(L"Always"),Always},{tr(L"Never"),Never}});
}
void notificationModes(HWND h,int mode,bool inherit) {
    fillModes(GetDlgItem(h,NOTIFICATIONS_CTL),mode,inherit,{{tr(L"Never"),NoNotifications},
        {tr(L"Count"),CountNotifications},{tr(L"Count and messages"),ReadNotifications}});
}
int selectedMode(HWND h,int id) {
    auto cb=GetDlgItem(h,id);
    return static_cast<int>(ComboBox_GetItemData(cb,ComboBox_GetCurSel(cb)));
}
// Says whether Windows lets the notifications be read, once they are wanted. The link leads to
// the setting of Windows.
void showAccess(HWND h,int mode,PCWSTR usual,PCWSTR blocked) {
    const HWND note=GetDlgItem(h,NOTIFICATIONS_NOTE);
    const bool allowed=mode<=NoNotifications || notifications::access()==notifications::Access::Allowed;
    SetWindowTextW(note,allowed?usual:blocked);
    // Without a link there is nothing to reach with the keyboard.
    const auto style=static_cast<DWORD>(GetWindowLongPtrW(note,GWL_STYLE));
    SetWindowLongPtrW(note,GWL_STYLE,static_cast<LONG_PTR>(allowed?style&~DWORD{WS_TABSTOP}:style|DWORD{WS_TABSTOP}));
}
// Choosing to see the notifications is what asks for them. Windows may have a question of its own.
void askAccess(int mode) {
    if (mode>NoNotifications && notifications::access()==notifications::Access::Unasked) notifications::request();
}
bool followsAccess(HWND h,LPARAM lp) {
    const auto note=reinterpret_cast<const NMHDR*>(lp);
    if (note->idFrom!=NOTIFICATIONS_NOTE || (note->code!=NM_CLICK && note->code!=NM_RETURN)) return false;
    // The menu stays under the editor of a tile: it lets Windows come above, until it opens again.
    if (const HWND menu=GetWindow(h,GW_OWNER)) SetWindowPos(menu,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    notifications::openSettings();
    return true;
}
struct ColorField {
    int hex=HEX_COLOR,swatch=COLORPICK,picker=EYEDROPPER,label=BACKGROUND_GROUP;
    bool sampling=false,writingHex=false,valid=true;
    unsigned sample=0;

    bool owns(WPARAM id) const {
        const int control=LOWORD(id);
        return control==hex || control==swatch || control==picker;
    }
    void refresh(HWND h,PCWSTR caption) const {
        SetDlgItemTextW(h,label,
            sampling?tr(L"Click to pick · Esc cancels"):
            valid?caption:tr(L"Enter a color as #RRGGBB"));
        InvalidateRect(GetDlgItem(h,swatch),nullptr,FALSE);
    }
    void reset(HWND h,unsigned color) {
        valid=true;
        showHex(h,color);
    }
    void showHex(HWND h,unsigned color) {
        wchar_t text[10]{};
        swprintf_s(text,L"#%06X",color);
        writingHex=true;
        SetDlgItemTextW(h,hex,text);
        writingHex=false;
    }
    // Read just the pixel under the pointer. Keep the preview stable so the
    // user can sample its icon without changing the source during capture.
    bool readPixel(HWND h) {
        POINT p{};
        if (!GetCursorPos(&p)) return false;
        HDC screen=GetDC(nullptr);
        if (!screen) return false;
        const COLORREF pixel=GetPixel(screen,p.x,p.y);
        ReleaseDC(nullptr,screen);
        if (pixel==CLR_INVALID) return false;
        const unsigned color=Color::MakeARGB(0,GetRValue(pixel),GetGValue(pixel),GetBValue(pixel));
        if (sample!=color) {
            sample=color;
            showHex(h,color);
            InvalidateRect(GetDlgItem(h,swatch),nullptr,FALSE);
        }
        return true;
    }
    enum class Change : std::uint8_t { Ignore, Refresh, Accept };
    Change command(HWND h,WPARAM wp,unsigned& color) {
        if (LOWORD(wp)==hex) {
            if (writingHex) return Change::Ignore;
            if (HIWORD(wp)==EN_KILLFOCUS && valid) showHex(h,color);
            if (HIWORD(wp)!=EN_CHANGE) return Change::Ignore;
            valid=parseColor(field(h,hex),color);
            return valid?Change::Accept:Change::Refresh;
        }
        if (LOWORD(wp)==swatch) {
            if (!pick(h,color)) return Change::Ignore;
            reset(h,color);
            return Change::Accept;
        }
        SetCapture(h);
        if (GetCapture()!=h) return Change::Ignore;
        sampling=true;
        sample=color;
        reset(h,color);
        SetCursor(LoadCursorW(nullptr,IDC_CROSS));
        return Change::Refresh;
    }

    // Only the click confirms the sample. While moving, the original
    // wallpaper and tiles remain available as sources for the eyedropper.
    enum class Capture : std::uint8_t { Skip, Handled, Cancel, Accept };
    Capture capture(UINT m,HWND h,WPARAM wp,unsigned& color) {
        bool accept=false;
        switch (m) {
        case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr,IDC_CROSS));return Capture::Handled;
        case WM_MOUSEMOVE: readPixel(h);return Capture::Handled;
        case WM_LBUTTONDOWN: accept=readPixel(h);break;
        case WM_ACTIVATE: if (LOWORD(wp)!=WA_INACTIVE) return Capture::Skip;break;
        case WM_RBUTTONDOWN: case WM_CAPTURECHANGED: case WM_CANCELMODE: case WM_CLOSE:break;
        case WM_COMMAND: if (LOWORD(wp)!=IDCANCEL) return Capture::Handled;break;
        default: return Capture::Skip;
        }
        sampling=false;
        if (GetCapture()==h) ReleaseCapture();
        SetCursor(LoadCursorW(nullptr,IDC_ARROW));
        if (accept) color=sample;
        showHex(h,color);
        return accept?Capture::Accept:Capture::Cancel;
    }
};

void drawColorButton(const DRAWITEMSTRUCT& d,unsigned color) {
    auto r=d.rcItem;
    const bool down=(d.itemState&ODS_SELECTED)!=0;
    DrawFrameControl(d.hDC,&r,DFC_BUTTON,DFCS_BUTTONPUSH|(down?DFCS_PUSHED:0));
    InflateRect(&r,-3,-3);
    if (d.CtlID==COLORPICK || d.CtlID==TINT_CTL || d.CtlID==FOLDER_CTL) {
        SetDCBrushColor(d.hDC,rgb(color).ToCOLORREF());
        FillRect(d.hDC,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    } else {
        Graphics g(d.hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const auto size=static_cast<float>(std::min(r.right-r.left,r.bottom-r.top));
        const float shift=(down?1.f:0.f)-size/2;
        g.TranslateTransform(static_cast<float>(r.left+r.right)/2+shift,static_cast<float>(r.top+r.bottom)/2+shift);
        g.ScaleTransform(size/20,size/20);
        const Color inkColor(Color::MakeARGB(255,32,36,41));
        Pen pen(inkColor,1.4f);
        const Point barrel[]={{11,6},{3,14},{2,18},{6,17},{14,9}};
        g.DrawPolygon(&pen,barrel,ARRAYSIZE(barrel));
        pen.SetWidth(2);
        g.DrawLine(&pen,9,5,15,11);
        pen.SetWidth(5);
        pen.SetLineCap(LineCapRound,LineCapRound,DashCapFlat);
        g.DrawLine(&pen,13,7,17,3);
    }
    if ((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)) DrawFocusRect(d.hDC,&r);
}
constexpr ColorField folderField{FOLDER_HEX,FOLDER_CTL,FOLDER_PICKER,FOLDER_LABEL};
struct StyleEditor {
    Appearance copy;
    bool active=false;
    StyleActions actions{};
    vector<language::Choice> languages{};
    ColorField tiles{},tint{TINT_HEX,TINT_CTL,TINT_PICKER,TINT_LABEL},folders=folderField;
    vector<std::pair<HWND,int>> pages{}; // Each control of a tab, with the index of that tab.
    Picture logo{};
    wil::unique_hfont nameFont{};
    bool looked=false; // For a new version, since the settings opened.
    static constexpr int live=3,about=5; // The index of the tab of the live tiles, and of the last one.

    // The resource lays the settings of each tab one band below those of the previous tab. Every
    // control moves up to the page and remembers its tab. What stands under the tabs stays.
    void arrangeTabs(HWND h) {
        const auto tabs=GetDlgItem(h,STYLE_TABS);
        for (const auto title:{tr(L"General"),tr(L"Layout"),tr(L"Tiles"),tr(L"Live tiles"),tr(L"Background"),tr(L"About")}) {
            TCITEMW item{};
            item.mask=TCIF_TEXT;
            item.pszText=const_cast<PWSTR>(title);
            TabCtrl_InsertItem(tabs,TabCtrl_GetItemCount(tabs),&item);
        }
        RECT band{0,0,0,300};
        MapDialogRect(h,&band);
        for (HWND control=GetWindow(h,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)) {
            const int id=GetDlgCtrlID(control);
            if (id==STYLE_TABS || id==STYLE_LINE || id==RESET_STYLE || id==IDOK || id==IDCANCEL) continue;
            RECT r{};
            GetWindowRect(control,&r);
            MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);
            const int tab=r.top/band.bottom;
            SetWindowPos(control,nullptr,r.left,r.top-tab*band.bottom,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
            pages.emplace_back(control,tab);
        }
        showTab(h,0);
    }
    void showTab(HWND h,int tab) {
        for (const auto& [control,own]:pages) ShowWindow(control,own==tab?SW_SHOWNA:SW_HIDE);
        showWidgets(h);
        // The tab says whether this version is the last one: it asks once.
        if (tab==about && !std::exchange(looked,true) && update::state().step!=update::Step::Available) update::check();
    }
    void loadAbout(HWND h) {
        const auto instance=GetModuleHandleW(nullptr);
        if (const auto found=FindResourceW(instance,MAKEINTRESOURCEW(ID_LOGO),RT_RCDATA)) {
            const wil::com_ptr_nothrow<IStream> stream(SHCreateMemStream(static_cast<const BYTE*>(LockResource(LoadResource(instance,found))),SizeofResource(instance,found)));
            if (stream) logo=std::make_shared<Bitmap>(stream.get());
        }
        LOGFONTW font{};
        GetObjectW(reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0)),sizeof(font),&font);
        font.lfHeight=font.lfHeight*8/5;
        font.lfWeight=FW_SEMIBOLD;
        nameFont.reset(CreateFontIndirectW(&font));
        SendDlgItemMessageW(h,ABOUT_NAME,WM_SETFONT,reinterpret_cast<WPARAM>(nameFont.get()),FALSE);
        SetDlgItemTextW(h,ABOUT_NAME,L"Tile in Start");
        SetDlgItemTextW(h,ABOUT_COPYRIGHT,(L"Version "+update::text(update::current())+L"\nCopyright "+update::copyright()).c_str());
        showUpdate(h);
    }
    void drawLogo(const DRAWITEMSTRUCT& d) const {
        FillRect(d.hDC,&d.rcItem,GetSysColorBrush(COLOR_3DFACE));
        if (!logo) return;
        Graphics g(d.hDC);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        const auto side=static_cast<int>(std::min(d.rcItem.right-d.rcItem.left,d.rcItem.bottom-d.rcItem.top));
        g.DrawImage(logo.get(),Rect(d.rcItem.left,d.rcItem.top,side,side));
    }
    // A piece of the menu: a tile for each thing that tiles can show of their applications.
    static void drawLiveTiles(const DRAWITEMSTRUCT& d) {
        constexpr float side=92,gap=8,margin=12,width=4*side+3*gap+2*margin;
        FillRect(d.hDC,&d.rcItem,GetSysColorBrush(COLOR_3DFACE));
        Graphics g(d.hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(textSmoothing());
        const float scale=static_cast<float>(d.rcItem.right)/width,height=static_cast<float>(d.rcItem.bottom)/scale;
        g.ScaleTransform(scale,scale);
        box(g,{0,0,width,height},background);
        Appearance style;
        style.labels=Always;
        float x=margin;
        const auto show=[&](const wstring& caption,const wstring& title,PCWSTR sign,unsigned color,Span size,const Notice& notice) {
            constexpr int length=64;
            const auto icon=std::make_shared<Bitmap>(length,length,PixelFormat32bppPARGB);
            Graphics picture(icon.get());
            picture.SetTextRenderingHint(TextRenderingHintAntiAlias);
            const Font signs(L"Segoe MDL2 Assets",length,FontStyleRegular,UnitPixel);
            const SolidBrush white(Color(255,255,255));
            picture.DrawString(sign,-1,&signs,PointF(0,0),StringFormat::GenericTypographic(),&white);
            Tile tile{{},title,{}};
            tile.color=color;
            tile.opacity=100;
            const RectF area(x,margin,static_cast<float>(size.across)*(side+gap)-gap,side);
            drawTile(g,style,tile,icon,area,false,false,size,TilePart::Whole,notice);
            label(g,caption,{area.X,area.GetBottom(),area.Width,height-area.GetBottom()},13,ink,false,true);
            x=area.GetRight()+gap;
        };
        Notice mail,music;
        mail.count=3;
        mail.color=0x0084ff;
        music.track=std::make_shared<players::Track>(players::Track{{},tr(L"Title"),tr(L"Artist"),{},true,true,true});
        show(tr(L"Notifications"),{},L"\xE715",0x253a63,{},mail);
        show(tr(L"Now playing"),{},L"\xE8D6",0x0078d4,{2,1},music);
        show(tr(L"Widgets"),L"21°",L"\xE706",0x4b7a91,{},{});
    }
    static void showUpdate(HWND h) {
        using update::Step;
        const auto now=update::state();
        const auto version=update::text(now.release.version);
        const bool found=now.step==Step::Available,installs=update::packaged();
        wstring status;
        if (FAILED(now.error)) status=found?tr(L"The update failed: {0}",update::describe(now.error)):tr(L"Unable to look for a new version: {0}",update::describe(now.error));
        else switch (now.step) {
        case Step::Checking: status=tr(L"Looking for a new version…");break;
        case Step::UpToDate: status=tr(L"This is the latest version.");break;
        case Step::Available: status=installs?tr(L"A new version is available."):tr(L"A new version can be downloaded from GitHub.");break;
        case Step::Downloading: status=tr(L"Downloading: {0} %",std::to_wstring(now.percent));break;
        case Step::Installing: status=tr(L"Installing. Tile in Start closes, then starts again.");break;
        case Step::Idle: break;
        }
        SetDlgItemTextW(h,UPDATE_STATUS,status.c_str());
        const bool idle=now.step==Step::Idle || now.step==Step::UpToDate || found;
        const HWND button=GetDlgItem(h,UPDATE_ACTION);
        SetWindowTextW(button,!found?tr(L"Check for updates"):installs?tr(L"Install version {0}",version).c_str():tr(L"Show version {0}",version).c_str());
        // A button that is turned off keeps the keyboard and lets none of the keys through.
        if (!idle && GetFocus()==button) SendMessageW(h,WM_NEXTDLGCTL,0,FALSE);
        EnableWindow(button,idle);
    }
    static void showWidgets(HWND h) {
        if (TabCtrl_GetCurSel(GetDlgItem(h,STYLE_TABS))!=live) return;
        wstring text=tr(L"To add a widget, right-click an empty place in the menu. <a>Find more widgets in the Microsoft Store</a>");
        // Without a package, Windows does not say which ones are installed.
        if (!update::packaged()) text+=wstring(L"\n")+tr(L"Only the installed version of Tile in Start can show widgets.");
        else if (!widgets::available()) text+=wstring(L"\n")+tr(L"No widget is installed on this computer.");
        wchar_t shown[512]{};
        GetDlgItemTextW(h,WIDGETS_NOTE,shown,ARRAYSIZE(shown));
        if (text!=shown) SetDlgItemTextW(h,WIDGETS_NOTE,text.c_str());
    }
    static void open(HWND h,const wstring& address) {ShellExecuteW(h,L"open",address.c_str(),nullptr,nullptr,SW_SHOWNORMAL);}
    void updateAction(HWND h) const {
        const auto now=update::state();
        if (now.step!=update::Step::Available) {update::check();return;}
        if (!update::packaged()) {open(h,update::releaseAddress(now.release.version));return;}
        const auto question=tr(L"Install version {0} of Tile in Start?",update::text(now.release.version))+L"\n\n"+
            tr(L"It is downloaded from GitHub and checked. Windows then closes Tile in Start, installs the new version and starts it again. Your settings are saved first.");
        if (MessageBoxW(h,question.c_str(),L"Tile in Start",MB_ICONQUESTION|MB_OKCANCEL|MB_DEFBUTTON2)==IDOK) actions.update();
    }

    struct Choice {ColorField* field; unsigned* color;};
    template<class Test> Choice choose(Test test) {
        if (test(tiles)) return {&tiles,&copy.tileColor};
        if (test(tint)) return {&tint,&copy.tint};
        if (test(folders)) return {&folders,&copy.folderColor};
        return {};
    }
    Choice sampling() {return choose([](const ColorField& f){return f.sampling;});}
    Choice owner(WPARAM id) {return choose([id](const ColorField& f){return f.owns(id);});}
    // Accepting a color or moving the slider detaches folders from the menu tint.
    void accept(HWND h,const ColorField* source) {
        if (source==&folders && copy.folderOpacity<0) copy.folderOpacity=copy.shade;
        if (source==&tint) loadFolders(h);
    }
    void loadFolders(HWND h) {
        if (copy.folderOpacity>=0) return;
        slider(h,FOLDER_ALPHA,100-copy.shade);
        copy.folderColor=copy.tint;
        folders.reset(h,copy.folderColor);
    }
    void showStart(HWND h) const {
        SetDlgItemTextW(h,ACTIVE_START,active?tr(L"Active menu: Tile in Start"):tr(L"Active menu: Windows"));
        SetDlgItemTextW(h,LOGIN_START,actions.startsAtLogin()?tr(L"At sign-in: Tile in Start"):tr(L"At sign-in: Windows"));
        SetDlgItemTextW(h,SWITCH_START,active?tr(L"Use the Windows menu"):tr(L"Turn on Tile in Start"));
    }
    void loadWallpaper(HWND h) const {
        auto cb=GetDlgItem(h,USE_WALL);
        ComboBox_ResetContent(cb);
        ComboBox_AddString(cb,tr(L"Windows wallpaper"));
        ComboBox_AddString(cb,tr(L"Solid color"));
        ComboBox_AddString(cb,tr(L"Choose a picture…"));
        if (!copy.image.empty()) ComboBox_AddString(cb,fs::path(copy.image).filename().c_str());
        ComboBox_SetCurSel(cb,!copy.wallpaper?1:copy.image.empty()?0:3);
    }
    void loadLanguages(HWND h) {
        const auto cb=GetDlgItem(h,LANGUAGE_CTL);
        ComboBox_ResetContent(cb);
        ComboBox_AddString(cb,tr(L"Windows language"));
        ComboBox_SetCurSel(cb,0);
        languages=language::choices();
        for (const auto& choice:languages) {
            const int index=ComboBox_AddString(cb,choice.name.c_str());
            if (same(choice.tag,copy.language)) ComboBox_SetCurSel(cb,index);
        }
    }
    void loadAnimation(HWND h) const {
        const auto cb=GetDlgItem(h,ANIMATION_CTL);
        ComboBox_ResetContent(cb);
        // In the order of Animation.
        ComboBox_AddString(cb,tr(L"Fade"));
        ComboBox_AddString(cb,tr(L"Slide"));
        ComboBox_AddString(cb,tr(L"Fade and slide"));
        ComboBox_SetCurSel(cb,static_cast<int>(copy.animation));
    }
    void loadPlace(HWND h) const {
        CheckDlgButton(h,FULL_SCREEN,copy.fullScreen?BST_CHECKED:BST_UNCHECKED);
        // In the order of Across and of Down.
        auto cb=GetDlgItem(h,ACROSS_CTL);
        ComboBox_ResetContent(cb);
        for (const auto* name:{tr(L"Left"),tr(L"Center"),tr(L"Right"),tr(L"Aligned with the Start button")}) ComboBox_AddString(cb,name);
        ComboBox_SetCurSel(cb,static_cast<int>(copy.across));
        cb=GetDlgItem(h,DOWN_CTL);
        ComboBox_ResetContent(cb);
        for (const auto* name:{tr(L"Top"),tr(L"Center"),tr(L"Bottom")}) ComboBox_AddString(cb,name);
        ComboBox_SetCurSel(cb,static_cast<int>(copy.down));
    }
    void showAccess(HWND h) const {
        tis::showAccess(h,copy.notifications,tr(L"If an app has notifications, Tile in Start can show how many there are."),
                        tr(L"Windows blocks access to notifications. <a>Open the Windows settings</a>"));
    }
    void load(HWND h) {
        loadLanguages(h);
        loadAnimation(h);
        loadPlace(h);
        auto cb=GetDlgItem(h,COLUMNS_CTL);
        ComboBox_ResetContent(cb);
        for (auto s : {L"3",L"4",L"5"}) ComboBox_AddString(cb,s);
        ComboBox_SetCurSel(cb,copy.columns-3);
        modes(h,copy.labels,false);
        notificationModes(h,copy.notifications,false);
        showAccess(h);
        copy.zoom=std::clamp(copy.zoom,20,maxZoom);
        slider(h,ZOOM,copy.zoom,20,maxZoom);
        slider(h,ALPHA_CTL,100-copy.opacity);
        slider(h,SHADE_CTL,copy.shade);
        slider(h,BLUR_CTL,copy.blur);
        tiles.reset(h,copy.tileColor);
        tint.reset(h,copy.tint);
        slider(h,FOLDER_ALPHA,100-folderFill(copy).opacity);
        folders.reset(h,copy.folderColor);
        loadFolders(h);
        loadWallpaper(h);
        CheckDlgButton(h,TRIM_STYLE,copy.trim?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,PLATE_STYLE,copy.replacePlate?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,PLAYING_STYLE,copy.playing?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,SCROLL_VERTICAL,copy.scrollVertical?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,SCROLL_HORIZONTAL,copy.scrollHorizontal?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,UPDATE_WEEKLY,copy.updates?BST_CHECKED:BST_UNCHECKED);
    }
    bool valid() const {return tiles.valid && tint.valid && folders.valid;}
    void refresh(HWND h) const {
        tiles.refresh(h,tr(L"Tile color"));
        tint.refresh(h,tr(L"Menu tint"));
        folders.refresh(h,tr(L"Open folders background"));
        EnableWindow(GetDlgItem(h,IDOK),valid());
        EnableWindow(GetDlgItem(h,DEFAULT_FOLDER),!folders.valid || copy.folderOpacity>=0);
        SetDlgItemTextW(h,FOLDER_ALPHA_TEXT,(std::to_wstring(100-folderFill(copy).opacity)+L" %").c_str());
        EnableWindow(GetDlgItem(h,SHADE_CTL),copy.wallpaper);
        for (const int id:{ACROSS_CTL,DOWN_CTL}) EnableWindow(GetDlgItem(h,id),!copy.fullScreen);
        const Appearance defaults;
        EnableWindow(GetDlgItem(h,DEFAULT_ZOOM),copy.zoom!=defaults.zoom);
        EnableWindow(GetDlgItem(h,DEFAULT_BG),!tiles.valid || copy.tileColor!=defaults.tileColor ||
                     copy.opacity!=defaults.opacity);
        EnableWindow(GetDlgItem(h,RESET_TINT),!tint.valid || copy.tint!=defaults.tint || copy.shade!=defaults.shade);
        SetDlgItemTextW(h,ALPHA_TEXT,(std::to_wstring(100-copy.opacity)+L" %").c_str());
        SetDlgItemTextW(h,ZOOM_TEXT,(std::to_wstring(copy.zoom)+L" %").c_str());
        SetDlgItemTextW(h,SHADE_TEXT,copy.wallpaper?(std::to_wstring(copy.shade)+L" %").c_str():L"—");
        // The blur, like the tint, acts on a picture: a plain colour has none.
        EnableWindow(GetDlgItem(h,BLUR_CTL),copy.wallpaper);
        SetDlgItemTextW(h,BLUR_TEXT,copy.wallpaper?(std::to_wstring(copy.blur)+L" %").c_str():L"—");
    }
};
INT_PTR CALLBACK appearance(HWND h,UINT m,WPARAM wp,LPARAM lp) {
    auto e=reinterpret_cast<StyleEditor*>(GetWindowLongPtrW(h,DWLP_USER));
    if (m==WM_INITDIALOG) {
        e=reinterpret_cast<StyleEditor*>(lp);
        translate(h);
        e->arrangeTabs(h);
        for (int id:{HEX_COLOR,TINT_HEX,FOLDER_HEX}) {
            centerEdit(GetDlgItem(h,id));
            SendDlgItemMessageW(h,id,EM_SETLIMITTEXT,7,0);
        }
        e->load(h);
        e->loadAbout(h);
        e->showStart(h);
        SetWindowLongPtrW(h,DWLP_USER,lp);
        e->refresh(h);
        return TRUE;
    }
    if (!e) return FALSE;
    if (m==WM_DESTROY) {
        // The settings outlive their window, and GDI+: its picture may not.
        e->logo.reset();
        return FALSE;
    }
    if (m==WM_NOTIFY && lp) {
        if (followsAccess(h,lp)) return TRUE;
        const auto note=reinterpret_cast<const NMHDR*>(lp);
        if ((note->idFrom==LICENSE_LINK || note->idFrom==SOURCE_LINK) && (note->code==NM_CLICK || note->code==NM_RETURN)) {
            StyleEditor::open(h,wstring(update::repository)+(note->idFrom==LICENSE_LINK?L"/blob/main/LICENSE":L""));
            return TRUE;
        }
        if (note->idFrom==WIDGETS_NOTE && (note->code==NM_CLICK || note->code==NM_RETURN)) {
            StyleEditor::open(h,widgets::store);
            return TRUE;
        }
        if (note->idFrom!=STYLE_TABS || note->code!=TCN_SELCHANGE) return FALSE;
        e->showTab(h,TabCtrl_GetCurSel(note->hwndFrom));
        return TRUE;
    }
    auto& a=e->copy;
    if (const auto choice=e->sampling(); choice.field) {
        const auto result=choice.field->capture(m,h,wp,*choice.color);
        if (result==ColorField::Capture::Accept || result==ColorField::Capture::Cancel) {
            if (result==ColorField::Capture::Accept) e->accept(h,choice.field);
            e->refresh(h);
            if (result==ColorField::Capture::Accept) e->actions.preview(a);
        }
        if (result!=ColorField::Capture::Skip) return TRUE;
    }
    if (m==WM_ACTIVATE) {
        // The user may come back from the setting of Windows, or from the Microsoft Store.
        if (LOWORD(wp)!=WA_INACTIVE) {
            e->showAccess(h);
            StyleEditor::showWidgets(h);
        }
        return FALSE;
    }
    if (m==WM_DRAWITEM && wp==LOGO && lp) {
        e->drawLogo(*drawItem(lp));
        return TRUE;
    }
    if (m==WM_DRAWITEM && wp==ABOUT_TILES && lp) {
        StyleEditor::drawLiveTiles(*drawItem(lp));
        return TRUE;
    }
    if (m==WM_CTLCOLORSTATIC && GetDlgCtrlID(reinterpret_cast<HWND>(lp))==ABOUT_CAPTION) {
        SetTextColor(reinterpret_cast<HDC>(wp),GetSysColor(COLOR_GRAYTEXT));
        SetBkColor(reinterpret_cast<HDC>(wp),GetSysColor(COLOR_3DFACE));
        return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_3DFACE));
    }
    if (m==WM_DRAWITEM && lp) {
        const auto choice=e->owner(wp);
        if (!choice.field) return FALSE;
        drawColorButton(*drawItem(lp),choice.field->sampling?choice.field->sample:*choice.color);
        return TRUE;
    }
    if (m==WM_HSCROLL && lp) {
        const int id=sliderId(lp);
        switch(id) {
        case ZOOM: a.zoom=value(h,id);break;
        case ALPHA_CTL: a.opacity=100-value(h,id);break;
        case SHADE_CTL: a.shade=value(h,id);e->loadFolders(h);break;
        case BLUR_CTL: a.blur=value(h,id);break;
        case FOLDER_ALPHA: a.folderOpacity=100-value(h,id);break;
        default: return FALSE;
        }
    } else if (m==WM_COMMAND) {
        const Appearance defaults;
        switch (LOWORD(wp)) {
        case HEX_COLOR: case COLORPICK: case EYEDROPPER:
        case TINT_HEX: case TINT_CTL: case TINT_PICKER:
        case FOLDER_HEX: case FOLDER_CTL: case FOLDER_PICKER: {
            const auto choice=e->owner(wp);
            if (!choice.field) return FALSE;
            const auto result=choice.field->command(h,wp,*choice.color);
            if (result==ColorField::Change::Ignore) return TRUE;
            if (result==ColorField::Change::Refresh) {e->refresh(h);return TRUE;}
            e->accept(h,choice.field);
            break;
        }
        case LANGUAGE_CTL: {
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            // Applied when the settings are saved.
            const int choice=ComboBox_GetCurSel(GetDlgItem(h,LANGUAGE_CTL));
            a.language=choice>0?e->languages.at(choice-1).tag:wstring();
            break;
        }
        case ANIMATION_CTL:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            // Seen the next time the menu goes or comes.
            a.animation=static_cast<Animation>(std::clamp(ComboBox_GetCurSel(GetDlgItem(h,ANIMATION_CTL)),0,2));
            break;
        case NOTIFICATIONS_CTL:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            a.notifications=selectedMode(h,NOTIFICATIONS_CTL);
            askAccess(a.notifications);
            e->showAccess(h);
            break;
        case COLUMNS_CTL: case VISIBILITY: case USE_WALL:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            if (LOWORD(wp)==COLUMNS_CTL) a.columns=3+ComboBox_GetCurSel(GetDlgItem(h,COLUMNS_CTL));
            else if (LOWORD(wp)==VISIBILITY) a.labels=selectedMode(h,VISIBILITY);
            else {
                const int choice=ComboBox_GetCurSel(GetDlgItem(h,USE_WALL));
                if (choice==2) {PostMessageW(h,WM_COMMAND,BROWSE,0);return TRUE;}
                if (choice==0 && !a.image.empty()) {
                    a.image.clear();
                    ComboBox_DeleteString(GetDlgItem(h,USE_WALL),3);
                }
                a.wallpaper=choice!=1;
            }
            break;
        case BROWSE: {
            auto path=browseImage(h);
            if (!path.empty()) {a.image=std::move(path);a.wallpaper=true;}
            e->loadWallpaper(h);
            break;
        }
        case DEFAULT_BG:
            a.tileColor=defaults.tileColor;a.opacity=defaults.opacity;
            e->tiles.reset(h,a.tileColor);
            slider(h,ALPHA_CTL,100-a.opacity);
            break;
        case RESET_TINT:
            a.tint=defaults.tint;a.shade=defaults.shade;
            e->tint.reset(h,a.tint);
            slider(h,SHADE_CTL,a.shade);
            e->loadFolders(h);
            break;
        case DEFAULT_FOLDER:
            a.folderOpacity=-1;
            e->loadFolders(h);
            break;
        case DEFAULT_ZOOM:
            a.zoom=defaults.zoom;slider(h,ZOOM,a.zoom,20,maxZoom);break;
        case TRIM_STYLE:
            a.trim=IsDlgButtonChecked(h,TRIM_STYLE)==BST_CHECKED;break;
        case PLATE_STYLE:
            a.replacePlate=IsDlgButtonChecked(h,PLATE_STYLE)==BST_CHECKED;break;
        case PLAYING_STYLE:
            a.playing=IsDlgButtonChecked(h,PLAYING_STYLE)==BST_CHECKED;break;
        case FULL_SCREEN:
            a.fullScreen=IsDlgButtonChecked(h,FULL_SCREEN)==BST_CHECKED;
            break;
        case ACROSS_CTL: case DOWN_CTL:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            a.across=static_cast<Across>(ComboBox_GetCurSel(GetDlgItem(h,ACROSS_CTL)));
            a.down=static_cast<Down>(ComboBox_GetCurSel(GetDlgItem(h,DOWN_CTL)));
            break;
        case SCROLL_VERTICAL:
            a.scrollVertical=IsDlgButtonChecked(h,SCROLL_VERTICAL)==BST_CHECKED;break;
        case SCROLL_HORIZONTAL:
            a.scrollHorizontal=IsDlgButtonChecked(h,SCROLL_HORIZONTAL)==BST_CHECKED;break;
        case UPDATE_WEEKLY:
            a.updates=IsDlgButtonChecked(h,UPDATE_WEEKLY)==BST_CHECKED;break;
        case UPDATE_ACTION:
            e->updateAction(h);
            return TRUE;
        case RESET_STYLE: a=defaults;e->load(h);break;
        case SWITCH_START:
            e->active=e->actions.switchStart();
            e->showStart(h);
            return TRUE;
        case IDOK: case IDCANCEL:
            if (LOWORD(wp)==IDOK && !e->valid()) return TRUE;
            DestroyWindow(h);
            e->actions.finish(LOWORD(wp)==IDOK);
            return TRUE;
        default:return FALSE;
        }
    } else return FALSE;
    e->refresh(h);
    e->actions.preview(a);
    return TRUE;
}
struct Editor {
    Tile copy;
    Picture pic;
    const Appearance& style;
    PreviewTile preview=nullptr;
    Picture contents{};
    ColorField color{},panel=folderField;
    int titleRows=1;
    // For a shortcut whose icon was replaced outside this program: its target and that icon.
    wstring original{},replacement{};
    bool plated=false; // The application declares a background of its own.

    bool application() const {return !copy.folder() && !copy.widget();}
    int narrowest() const {return copy.full?narrowestWidget:1;}
    // The places the preview shows the tile on.
    Span shown() const {return spanOf(copy,largestSpan);}
    // The tile as the preview shows it, in the middle of the room given: its longer side is as
    // long as a tile of one place, and the gap between two places keeps its share.
    RectF shape(float roomX,float roomY) const {
        const auto size=shown();
        const float across=static_cast<float>(size.across)*128-4,down=static_cast<float>(size.down)*128-4;
        const float fit=124/std::max(across,down);
        return {(roomX-across*fit)/2,(roomY-down*fit)/2,across*fit,down*fit};
    }
    void loadSize(HWND h) const {
        const auto show=[&](int arrows,int places) {
            SendDlgItemMessageW(h,arrows,UDM_SETRANGE32,static_cast<WPARAM>(arrows==WIDTH_SPIN?narrowest():1),largestSpan);
            SendDlgItemMessageW(h,arrows,UDM_SETPOS32,0,places);
        };
        show(WIDTH_SPIN,copy.width);
        show(HEIGHT_SPIN,copy.height);
    }

    // The sizes of a widget that its icon can open.
    void loadOpened(HWND h) const {
        const std::array<PCWSTR,3> names{tr(L"Small"),tr(L"Medium"),tr(L"Large")};
        const auto sizes=widgets::sizes(copy.app.id.substr(wcslen(widgetPrefix)));
        vector<std::pair<PCWSTR,int>> choices;
        choices.reserve(sizes.size());
        for (const int size:sizes) choices.emplace_back(names.at(static_cast<size_t>(size)),size);
        fillModes(GetDlgItem(h,WIDGET_SIZE),widgets::nearest(sizes,copy.opens),false,choices);
    }

    // The icon the tile had before anyone changed it.
    bool defaultIcon() const {
        return original.empty()?copy.image.empty():same(copy.image,original) && !copy.imageIndex;
    }

    void loadPicture() {
        pic=picture(copy,iconTrim(style,copy));
        if (!pic && copy.folder()) pic=contents;
    }

    void fitTitle(HWND h) {
        const auto title=GetDlgItem(h,TITLE);
        const int rows=std::clamp(Edit_GetLineCount(title),1,3);
        if (rows==titleRows) return;
        RECT unit{0,0,0,9};
        MapDialogRect(h,&unit);
        const int delta=(rows-titleRows)*unit.bottom;
        titleRows=rows;
        grow(title,delta);
        if (!copy.folder()) return; // The two settings of an application stand below or beside the field.
        for (int id:folderControls) lower(GetDlgItem(h,id),delta);
        lowerButtons(h,delta);
    }
    static constexpr int folderControls[]={FOLDER_LINE,FOLDER_LABEL,FOLDER_HEX,FOLDER_CTL,FOLDER_PICKER,
        DEFAULT_FOLDER,FOLDER_ALPHA_LABEL,FOLDER_ALPHA_TEXT,FOLDER_ALPHA};
    static constexpr int tileControls[]={NOTIFICATIONS_NOTE,NOTIFICATIONS_CTL,PLAYING_TILE};
    static void grow(HWND window,int delta) {
        RECT r{};
        GetWindowRect(window,&r);
        SetWindowPos(window,nullptr,0,0,r.right-r.left,r.bottom-r.top+delta,
                     SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);
    }
    static void lower(HWND control,int delta) {
        RECT r{};
        GetWindowRect(control,&r);
        MapWindowPoints(nullptr,GetParent(control),reinterpret_cast<POINT*>(&r),2);
        SetWindowPos(control,nullptr,r.left,r.top+delta,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
    }
    static void lowerButtons(HWND h,int delta) {
        grow(h,delta);
        for (int id:{RESET_TILE,IDOK,IDCANCEL}) lower(GetDlgItem(h,id),delta);
    }
    // What only a folder has, or only the tile of an application.
    template<size_t count> static void showControls(HWND h,const int (&controls)[count],LONG height) {
        RECT unit{0,0,0,height};
        MapDialogRect(h,&unit);
        lowerButtons(h,unit.bottom);
        for (int id:controls) ShowWindow(GetDlgItem(h,id),SW_SHOWNA);
    }
    void showAccess(HWND h) const {
        tis::showAccess(h,notificationMode(style,copy),tr(L"Notifications"),tr(L"Notifications: <a>blocked by Windows</a>"));
    }

    void showImageName(HWND h) const {
        const auto name=defaultIcon()?wstring():fs::path(copy.image.empty()?replacement:copy.image).filename().wstring();
        SetDlgItemTextW(h,IMAGEPATH,!name.empty()?name.c_str():
                        copy.folder()?tr(L"Folder contents"):tr(L"App icon"));
    }
    // The layout and the global settings store opacity. Only this slider
    // presents the complementary value, transparency.
    void loadTransparency(HWND h) const {
        slider(h,ALPHA_CTL,100-(copy.opacity<0?style.opacity:copy.opacity));
    }
    void load(HWND h) {
        modes(h,copy.labels,true);
        notificationModes(h,copy.notifications,true);
        if (application()) showAccess(h);
        if (copy.opacity<0) copy.color=style.tileColor;
        loadTransparency(h);
        CheckRadioButton(h,WIDGET_ICON,WIDGET_FULL,copy.full?WIDGET_FULL:WIDGET_ICON);
        if (copy.widget()) loadOpened(h);
        if (copy.scale) copy.scale=std::clamp(copy.scale,20,zoomLimit(copy));
        loadSize(h);
        fitZoom(h);
        showImageName(h);
        SetDlgItemTextW(h,TITLE,copy.title.c_str());
        fitTitle(h);
        color.reset(h,copy.color);
        loadPanel(h);
    }
    void loadPanel(HWND h) {
        const auto fill=folderFill(style,copy);
        copy.folderColor=fill.color;
        slider(h,FOLDER_ALPHA,100-fill.opacity);
        panel.reset(h,fill.color);
    }
    // The range depends on whether a folder shows an image or its contents, and on the places
    // the tile spans.
    void fitZoom(HWND h) {
        slider(h,ZOOM,copy.scale?copy.scale:style.zoom,20,zoomLimit(copy));
        fitPosition(h);
    }
    void fitPosition(HWND h) {
        const auto area=shape(0,0);
        const auto fit=fitIcon(iconZoom(style,copy),pic?pic->GetWidth():0,pic?pic->GetHeight():0,{area.Width,area.Height},shown());
        copy.x=std::clamp(copy.x,-fit.maxX,fit.maxX);
        copy.y=std::clamp(copy.y,-fit.maxY,fit.maxY);
        slider(h,XPOS,copy.x,-fit.maxX,fit.maxX);
        slider(h,YPOS,copy.y,-fit.maxY,fit.maxY);
        EnableWindow(GetDlgItem(h,XPOS),fit.maxX>0);
        EnableWindow(GetDlgItem(h,YPOS),fit.maxY>0);
    }
    void refreshControls(HWND h) const {
        EnableWindow(GetDlgItem(h,DEFAULT_BG),copy.opacity>=0 || !color.valid);
        EnableWindow(GetDlgItem(h,DEFAULT_ZOOM),copy.scale!=0);
        EnableWindow(GetDlgItem(h,WIDGET_SIZE),!copy.full);
        CheckDlgButton(h,TRIM_TILE,copy.trim==UseGlobal?BST_INDETERMINATE:copy.trim?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,PLATE_TILE,copy.replacePlate==UseGlobal?BST_INDETERMINATE:copy.replacePlate?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,PLAYING_TILE,copy.playing==UseGlobal?BST_INDETERMINATE:copy.playing?BST_CHECKED:BST_UNCHECKED);
        EnableWindow(GetDlgItem(h,PLATE_TILE),plated);
        EnableWindow(GetDlgItem(h,RESETICON),!defaultIcon());
        EnableWindow(GetDlgItem(h,IDOK),color.valid && panel.valid);
        color.refresh(h,tr(L"Background color"));
        panel.refresh(h,tr(L"Open folder background"));
        EnableWindow(GetDlgItem(h,DEFAULT_FOLDER),copy.folderOpacity>=0 || !panel.valid);
        SetDlgItemTextW(h,FOLDER_ALPHA_TEXT,(std::to_wstring(value(h,FOLDER_ALPHA))+L" %").c_str());
        SetDlgItemTextW(h,ALPHA_TEXT,(std::to_wstring(value(h,ALPHA_CTL))+L" %").c_str());
        SetDlgItemTextW(h,ZOOM_TEXT,(std::to_wstring(value(h,ZOOM))+L" %").c_str());
        InvalidateRect(GetDlgItem(h,PREVIEW),nullptr,FALSE);
    }
    void useCustomColor() {
        // A custom background stores both RGB and the current opacity.
        if (copy.opacity<0) copy.opacity=style.opacity;
    }
    void useCustomPanel() {
        if (copy.folderOpacity<0) copy.folderOpacity=folderFill(style).opacity;
    }
};

INT_PTR CALLBACK editor(HWND h,UINT m,WPARAM wp,LPARAM lp) {
    // The modal editor runs its own message loop.
    if (m==WM_SYSCOMMAND && (wp&0xfff0u)==SC_CLOSE && GetKeyState(VK_F4)<0) return TRUE;
    auto e=reinterpret_cast<Editor*>(GetWindowLongPtrW(h,DWLP_USER));
    if (m==WM_INITDIALOG) {
        e=reinterpret_cast<Editor*>(lp);
        translate(h);
        centerEdit(GetDlgItem(h,HEX_COLOR));
        centerEdit(GetDlgItem(h,TITLE));
        SendDlgItemMessageW(h,HEX_COLOR,EM_SETLIMITTEXT,7,0);
        SendDlgItemMessageW(h,WIDTH_CTL,EM_SETLIMITTEXT,1,0);
        SendDlgItemMessageW(h,HEIGHT_CTL,EM_SETLIMITTEXT,1,0);
        centerEdit(GetDlgItem(h,FOLDER_HEX));
        SendDlgItemMessageW(h,FOLDER_HEX,EM_SETLIMITTEXT,7,0);
        if (e->copy.folder()) {
            SetWindowTextW(h,tr(L"Customize folder"));
            Editor::showControls(h,Editor::folderControls,41);
        } else if (e->application()) Editor::showControls(h,Editor::tileControls,32);
        e->load(h);
        SetWindowLongPtrW(h,DWLP_USER,lp);
        e->refreshControls(h);
        return TRUE;
    }
    if (!e) return FALSE;
    auto& t=e->copy;
    if (e->color.sampling || e->panel.sampling) {
        const bool opened=e->panel.sampling;
        const auto result=opened?e->panel.capture(m,h,wp,t.folderColor):e->color.capture(m,h,wp,t.color);
        if (result==ColorField::Capture::Accept || result==ColorField::Capture::Cancel) {
            if (result==ColorField::Capture::Accept) {
                if (opened) e->useCustomPanel();
                else e->useCustomColor();
            }
            e->refreshControls(h);
            if (e->preview) e->preview(t,e->pic);
        }
        if (result!=ColorField::Capture::Skip) return TRUE;
    }
    if (m==WM_SETCURSOR && !t.widget() && (wp==reinterpret_cast<WPARAM>(GetDlgItem(h,PREVIEW)) ||
                            wp==reinterpret_cast<WPARAM>(GetDlgItem(h,IMAGEPATH)))) {
        SetCursor(LoadCursorW(nullptr,IDC_HAND));
        return TRUE;
    }
    if (m==WM_NOTIFY && lp && followsAccess(h,lp)) return TRUE;
    if (m==WM_ACTIVATE) {
        if (LOWORD(wp)!=WA_INACTIVE && e->application()) e->showAccess(h);
        return FALSE;
    }
    const auto* drawing=m==WM_DRAWITEM?drawItem(lp):nullptr;
    if (drawing && wp==IMAGEPATH) {
        const auto& d=*drawing;
        auto r=d.rcItem;
        FillRect(d.hDC,&r,GetSysColorBrush(COLOR_3DFACE));
        const auto name=field(h,IMAGEPATH);
        constexpr UINT flags=DT_CENTER|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX;
        auto bounds=r;
        const int height=DrawTextW(d.hDC,name.c_str(),-1,&bounds,flags|DT_CALCRECT);
        r.top+=std::max(0L,(r.bottom-r.top-height)/2);
        SetBkMode(d.hDC,TRANSPARENT);
        DrawTextW(d.hDC,name.c_str(),-1,&r,flags|DT_END_ELLIPSIS);
        return TRUE;
    }
    if (drawing && (wp==COLORPICK || wp==EYEDROPPER)) {
        drawColorButton(*drawing,e->color.sampling?e->color.sample:t.color);
        return TRUE;
    }
    if (drawing && e->panel.owns(wp)) {
        drawColorButton(*drawing,e->panel.sampling?e->panel.sample:t.folderColor);
        return TRUE;
    }
    if (drawing && wp==PREVIEW) {
        const auto* d=drawing;
        Graphics g(d->hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(textSmoothing());
        g.Clear(rgb(background));
        float sx=(float)d->rcItem.right,sy=(float)d->rcItem.bottom;
        float scale=std::min(sx,sy)/150.f;
        g.ScaleTransform(scale,scale);
        auto area=e->shape(sx/scale,sy/scale);
        if (t.widget() && !t.full) {
            // What it says keeps its proportion to the tile.
            const float fit=area.Width/(static_cast<float>(e->shown().across)*128-4);
            g.ScaleTransform(fit,fit);
            area={area.X/fit,area.Y/fit,area.Width/fit,area.Height/fit};
        }
        drawTile(g,e->style,t,e->pic,area,false,false,e->shown(),TilePart::Whole,{},cardOf(e->style,t,e->shown()).get());
        return TRUE;
    }
    if (m==WM_HSCROLL && lp) {
        const int id=sliderId(lp);
        switch (id) {
        case ZOOM:t.scale=value(h,id);e->fitPosition(h);break;
        case ALPHA_CTL:t.opacity=100-value(h,id);break;
        case FOLDER_ALPHA:t.folderOpacity=100-value(h,id);break;
        case XPOS:t.x=value(h,id);break;
        case YPOS:t.y=value(h,id);break;
        default:return FALSE;
        }
    } else if (m==WM_COMMAND) {
        switch (LOWORD(wp)) {
        case IDOK:
            if (e->color.valid && e->panel.valid) EndDialog(h,IDOK);
            return TRUE;
        case IDCANCEL: EndDialog(h,IDCANCEL);return TRUE;
        case RESET_TILE: {
            auto initial=newTile(t.app);
            initial.children=std::move(t.children);
            initial.sections=std::move(t.sections);
            initial.newRow=t.newRow;
            t=std::move(initial);
            e->loadPicture();
            e->load(h);
            break;
        }
        case TITLE:
            if (HIWORD(wp)!=EN_CHANGE) return FALSE;
            t.title=field(h,TITLE);
            e->fitTitle(h);
            break;
        case VISIBILITY:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            t.labels=selectedMode(h,VISIBILITY);
            break;
        case NOTIFICATIONS_CTL:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            t.notifications=selectedMode(h,NOTIFICATIONS_CTL);
            askAccess(t.notifications);
            e->showAccess(h);
            break;
        case HEX_COLOR: case COLORPICK: case EYEDROPPER: {
            const auto result=e->color.command(h,wp,t.color);
            if (result==ColorField::Change::Ignore) return TRUE;
            if (result==ColorField::Change::Accept) e->useCustomColor();
            break;
        }
        case FOLDER_HEX: case FOLDER_CTL: case FOLDER_PICKER: {
            const auto result=e->panel.command(h,wp,t.folderColor);
            if (result==ColorField::Change::Ignore) return TRUE;
            if (result==ColorField::Change::Accept) e->useCustomPanel();
            break;
        }
        case DEFAULT_FOLDER:
            t.folderOpacity=-1;
            e->loadPanel(h);
            break;
        case DEFAULT_BG:
            t.opacity=-1;
            t.color=e->style.tileColor;
            e->loadTransparency(h);
            e->color.reset(h,t.color);
            break;
        case DEFAULT_ZOOM:
            t.scale=0;
            e->fitZoom(h);
            break;
        case WIDGET_ICON: case WIDGET_FULL:
            t.full=LOWORD(wp)==WIDGET_FULL;
            if (t.width<e->narrowest()) resize(t,{narrowestWidget,std::max(t.height,narrowestWidget)},singleZoom(t));
            e->loadSize(h);
            break;
        case WIDGET_SIZE:
            if (HIWORD(wp)!=CBN_SELCHANGE) return FALSE;
            t.opens=selectedMode(h,WIDGET_SIZE);
            break;
        case WIDTH_CTL: case HEIGHT_CTL: {
            // A field left on anything but a size gets the size in use back.
            if (HIWORD(wp)==EN_KILLFOCUS) {e->loadSize(h);return TRUE;}
            if (HIWORD(wp)!=EN_CHANGE) return FALSE;
            BOOL read=FALSE;
            const int places=static_cast<int>(GetDlgItemInt(h,LOWORD(wp),&read,FALSE));
            if (!read || places<(LOWORD(wp)==WIDTH_CTL?e->narrowest():1) || places>largestSpan) return TRUE;
            const int width=LOWORD(wp)==WIDTH_CTL?places:t.width,height=LOWORD(wp)==HEIGHT_CTL?places:t.height;
            if (width==t.width && height==t.height) return TRUE;
            // A smaller tile allows less zoom: the zoom comes down with it.
            resize(t,{width,height},singleZoom(t));
            e->fitZoom(h);
            break;
        }
        case TRIM_TILE: {
            const auto st=IsDlgButtonChecked(h,TRIM_TILE);
            t.trim=st==BST_CHECKED?1:st==BST_INDETERMINATE?int{UseGlobal}:0;
            e->loadPicture();
            e->fitZoom(h);
            break;
        }
        case PLATE_TILE: {
            const auto st=IsDlgButtonChecked(h,PLATE_TILE);
            t.replacePlate=st==BST_CHECKED?1:st==BST_INDETERMINATE?int{UseGlobal}:0;
            break;
        }
        case PLAYING_TILE: {
            const auto st=IsDlgButtonChecked(h,PLAYING_TILE);
            t.playing=st==BST_CHECKED?1:st==BST_INDETERMINATE?int{UseGlobal}:0;
            break;
        }
        case PREVIEW: case IMAGEPATH: case RESETICON: {
            if (LOWORD(wp)==RESETICON) {t.image=e->original;t.imageIndex=0;}
            else {
                if (HIWORD(wp)!=STN_DBLCLK) return FALSE;
                // The picker opens on the icon in use: the chosen image, or the program's own icon.
                // A target without icons of its own, such as a script, has nothing to open on.
                auto file=e->defaultIcon() && !e->original.empty()?wstring():t.image;
                int index=file.empty()?0:t.imageIndex;
                const bool native=t.image.empty() && nativeIcon(t.app,file,index);
                const auto before=file;
                const int beforeIndex=index;
                if (!chooseIcon(h,tr(L"Icon — {0}",t.title.empty()?t.app.name:t.title),file,index)) return TRUE;
                // Confirming the program's own icon changes nothing: the tile keeps following it.
                if (native && same(file,before) && index==beforeIndex) return TRUE;
                t.image=std::move(file);
                t.imageIndex=index;
            }
            e->loadPicture();
            e->fitZoom(h);
            e->showImageName(h);
            break;
        }
        default: return FALSE;
        }
    } else return FALSE;
    e->refreshControls(h);
    if (e->preview) e->preview(t,e->pic);
    return TRUE;
}
}
HWND editAppearance(const Appearance& a,bool active,const StyleActions& actions) {
    // The single modeless settings window outlives this call.
    static StyleEditor data{};
    data={a,active,actions};
    return CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_STYLE),nullptr,appearance,(LPARAM)&data);
}
void showAbout(HWND settings) {
    TabCtrl_SetCurSel(GetDlgItem(settings,STYLE_TABS),StyleEditor::about);
    reinterpret_cast<StyleEditor*>(GetWindowLongPtrW(settings,DWLP_USER))->showTab(settings,StyleEditor::about);
}
void showUpdate(HWND settings) {StyleEditor::showUpdate(settings);}
void showWidgets(HWND settings) {StyleEditor::showWidgets(settings);}
bool editTile(HWND parent,Tile& t,const Appearance& a,PreviewTile preview,const Picture& contents) {
    Editor data{t,{},a,preview,contents};
    int index=0;
    if (data.application() && replacedIcon(t.app,data.original)) nativeIcon(t.app,data.replacement,index);
    data.loadPicture();
    unsigned plate=0;
    data.plated=!t.folder() && appPlate(t.app,plate);
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(t.widget()?ID_EDIT_WIDGET:ID_EDIT),parent,editor,(LPARAM)&data)!=IDOK) return false;
    t=std::move(data.copy);
    return true;
}
}
