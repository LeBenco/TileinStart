#include "card.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <cmath>
#include <optional>

namespace tis::cards {
using namespace Gdiplus;
namespace {
using namespace winrt::Windows::Data::Json;

// The values that an expression of the template reads.
struct Scope {
    IJsonValue data{nullptr},root{nullptr};
    int index=0; // Of the element, among those repeated for a list.
    Host host{};
};
bool holds(const IJsonValue& value) {
    if (!value || value.ValueType()==JsonValueType::Null) return false;
    return value.ValueType()!=JsonValueType::Boolean || value.GetBoolean();
}
wstring written(const IJsonValue& value) {
    if (!value || value.ValueType()==JsonValueType::Null) return {};
    return wstring(value.ValueType()==JsonValueType::String?value.GetString():value.Stringify());
}
IJsonValue member(const IJsonValue& value,const wstring& name) {
    if (!value || value.ValueType()!=JsonValueType::Object) return nullptr;
    const auto object=value.GetObject();
    return object.HasKey(name)?object.GetNamedValue(name):nullptr;
}
// The part of the template language that the widgets of Windows use: names, texts, numbers,
// comparisons, "!", "&&", "||", "a ? b : c" and if(a, b, c). Anything else throws.
class Expression {
public:
    Expression(const wstring& source,const Scope& values) : text(source),scope(values) {}
    IJsonValue value() {
        auto result=choice();
        skip();
        if (at!=text.size()) fail();
        return result;
    }
private:
    [[noreturn]] static void fail() {throw std::runtime_error("Unknown expression");}
    void skip() {while (at<text.size() && iswspace(text[at])) ++at;}
    bool take(const wchar_t* sign) {
        skip();
        const size_t length=wcslen(sign);
        if (text.compare(at,length,sign)!=0) return false;
        at+=length;
        return true;
    }
    void expect(const wchar_t* sign) {if (!take(sign)) fail();}
    static IJsonValue truth(bool value) {return JsonValue::CreateBooleanValue(value);}
    IJsonValue choice() {
        if (++depth>50) fail();
        auto result=either();
        if (take(L"?")) {
            auto yes=choice();
            expect(L":");
            auto no=choice();
            result=holds(result)?yes:no;
        }
        --depth;
        return result;
    }
    IJsonValue either() {
        auto left=both();
        while (take(L"||")) {
            const auto right=both();
            left=truth(holds(left) || holds(right));
        }
        return left;
    }
    IJsonValue both() {
        auto left=comparison();
        while (take(L"&&")) {
            const auto right=comparison();
            left=truth(holds(left) && holds(right));
        }
        return left;
    }
    IJsonValue comparison() {
        auto left=single();
        for (const auto* sign:{L"==",L"!=",L"<=",L">=",L"<",L">"}) {
            if (!take(sign)) continue;
            const auto right=single();
            const bool numbers=left && right && left.ValueType()==JsonValueType::Number && right.ValueType()==JsonValueType::Number;
            const auto difference=numbers?left.GetNumber()-right.GetNumber():written(left).compare(written(right));
            switch (sign[0]) {
            case L'=': return truth(difference==0);
            case L'!': return truth(difference!=0);
            case L'<': return truth(difference<0 || (sign[1] && difference==0));
            default: return truth(difference>0 || (sign[1] && difference==0));
            }
        }
        return left;
    }
    IJsonValue single() {
        skip();
        if (at==text.size()) fail();
        const wchar_t c=text[at];
        if (c==L'!') {
            ++at;
            if (++depth>50) fail();
            const auto value=single();
            --depth;
            return truth(!holds(value));
        }
        if (take(L"(")) {
            auto value=choice();
            expect(L")");
            return value;
        }
        if (c==L'\'' || c==L'"') {
            const auto end=text.find(c,at+1);
            if (end==wstring::npos) fail();
            const auto start=std::exchange(at,end+1)+1;
            return JsonValue::CreateStringValue(text.substr(start,end-start));
        }
        if (iswdigit(c) || c==L'-') {
            wchar_t* end=nullptr;
            const double number=wcstod(text.c_str()+at,&end);
            if (end==text.c_str()+at) fail();
            at=static_cast<size_t>(end-text.c_str());
            return JsonValue::CreateNumberValue(number);
        }
        return named();
    }
    wstring name() {
        const size_t start=at;
        while (at<text.size() && (iswalnum(text[at]) || text[at]==L'_' || text[at]==L'$')) ++at;
        if (at==start) fail();
        return text.substr(start,at-start);
    }
    IJsonValue named() {
        const auto first=name();
        if (first==L"true" || first==L"false") return truth(first==L"true");
        if (first==L"null") return nullptr;
        if (take(L"(")) {
            if (first!=L"if") fail();
            const auto condition=choice();
            expect(L",");
            auto yes=choice();
            expect(L",");
            auto no=choice();
            expect(L")");
            return holds(condition)?yes:no;
        }
        if (first==L"$host") {
            expect(L".");
            const auto what=name();
            if (what==L"hostTheme") return JsonValue::CreateStringValue(scope.host.light?L"light":L"dark");
            if (what==L"widgetSize") return JsonValue::CreateStringValue(scope.host.size==0?L"small":scope.host.size==1?L"medium":L"large");
            // The others tell what else the host can show: a header of its own, a web page, an animation.
            return truth(false);
        }
        if (first==L"$index") return JsonValue::CreateNumberValue(scope.index);
        auto value=first==L"$data"?scope.data:first==L"$root"?scope.root:member(scope.data,first);
        while (true) {
            if (take(L".")) value=member(value,name());
            else if (take(L"[")) {
                const auto key=choice();
                expect(L"]");
                if (key && key.ValueType()==JsonValueType::Number && value && value.ValueType()==JsonValueType::Array) {
                    const auto list=value.GetArray();
                    const double i=key.GetNumber();
                    value=i>=0 && i<list.Size()?list.GetAt(static_cast<std::uint32_t>(i)):nullptr;
                } else value=member(value,written(key));
            } else return value;
        }
    }
    const wstring& text;
    const Scope& scope;
    size_t at=0;
    int depth=0;
};
// The end of the expression that starts after "${": the brace that closes it, outside texts.
size_t closing(const wstring& text,size_t at) {
    int open=0;
    for (wchar_t quote=0;at<text.size();++at) {
        const wchar_t c=text[at];
        if (quote) {if (c==quote) quote=0;}
        else if (c==L'\'' || c==L'"') quote=c;
        else if (c==L'{') ++open;
        else if (c==L'}' && open--==0) return at;
    }
    return wstring::npos;
}
// A text that is a single expression gives its value, whatever its type. One that cannot be
// understood gives nothing.
IJsonValue filled(const IJsonValue& value,const Scope& scope) {
    if (!value || value.ValueType()!=JsonValueType::String) return value;
    const wstring text(value.GetString());
    wstring result;
    for (size_t at=0;;) {
        const auto start=text.find(L"${",at);
        const auto end=start==wstring::npos?start:closing(text,start+2);
        if (end==wstring::npos) {
            if (!at) return value;
            return JsonValue::CreateStringValue(result+text.substr(at));
        }
        IJsonValue inner{nullptr};
        try {inner=Expression(text.substr(start+2,end-start-2),scope).value();}
        catch (const std::exception&) {inner=nullptr;}
        if (!start && end+1==text.size()) return inner;
        result+=text.substr(at,start-at)+written(inner);
        at=end+1;
    }
}
// "2027-01-02T16:00:00Z" in the time zone and the format of the user.
wstring moment(const wstring& date,const wstring& style,bool day) {
    SYSTEMTIME utc{},local{};
    int hours=0,minutes=0;
    wchar_t zone=L'Z';
    const int read=swscanf_s(date.c_str(),L"%4hu-%2hu-%2huT%2hu:%2hu:%2hu%c%2d:%2d",&utc.wYear,&utc.wMonth,&utc.wDay,&utc.wHour,&utc.wMinute,&utc.wSecond,&zone,1,&hours,&minutes);
    if (read<6) return date;
    FILETIME file{};
    if (!SystemTimeToFileTime(&utc,&file)) return date;
    ULARGE_INTEGER time{{file.dwLowDateTime,file.dwHighDateTime}};
    const auto offset=static_cast<std::int64_t>(hours*60+minutes)*60*10000000*(zone==L'+'?-1:zone==L'-'?1:0);
    time.QuadPart+=static_cast<ULONGLONG>(offset);
    file={time.LowPart,time.HighPart};
    if (!FileTimeToSystemTime(&file,&utc) || !SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local)) return date;
    wchar_t text[128]{};
    if (day) GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,style.empty() || same(style,L"COMPACT")?DATE_SHORTDATE:DATE_LONGDATE,&local,nullptr,text,ARRAYSIZE(text),nullptr);
    else GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,TIME_NOSECONDS,&local,nullptr,text,ARRAYSIZE(text));
    return text;
}
// A text as it shows: its dates in the format of the user, without the marks of bold words, and
// with a true minus before a number: a line can end after a hyphen.
wstring shown(wstring text) {
    for (const bool day:{true,false}) {
        const wstring mark=day?L"{{DATE(":L"{{TIME(";
        for (size_t at=0;(at=text.find(mark,at))!=wstring::npos;) {
            const auto end=text.find(L")}}",at);
            if (end==wstring::npos) break;
            const auto inside=text.substr(at+mark.size(),end-at-mark.size());
            const auto comma=inside.find(L',');
            auto style=comma==wstring::npos?wstring():inside.substr(comma+1);
            style.erase(0,style.find_first_not_of(L' '));
            const auto written=moment(inside.substr(0,comma),style,day);
            text.replace(at,end+3-at,written);
            at+=written.size();
        }
    }
    for (size_t at=0;(at=text.find(L"**",at))!=wstring::npos;) text.erase(at,2);
    for (size_t at=0;(at=text.find(L'-',at))!=wstring::npos;++at)
        if (at+1<text.size() && iswdigit(text[at+1]) && (at==0 || !iswalnum(text[at-1]))) text[at]=L'\x2212';
    return text;
}

class Reader {
public:
    explicit Reader(const Host& shownBy) : host(shownBy) {}
    Element card(const JsonObject& pattern,const IJsonValue& data) const {
        const Scope scope{data,data,0,host};
        Element body;
        body.link=page(pattern,scope);
        body.down=side(word(pattern,L"verticalContentAlignment",scope));
        body.children=list(pattern,L"body",scope);
        return body;
    }
private:
    static IJsonValue get(const JsonObject& object,const wchar_t* key,const Scope& scope) {
        return object.HasKey(key)?filled(object.GetNamedValue(key),scope):nullptr;
    }
    static wstring word(const JsonObject& object,const wchar_t* key,const Scope& scope) {return written(get(object,key,scope));}
    static bool flag(const JsonObject& object,const wchar_t* key,const Scope& scope) {return holds(get(object,key,scope));}
    static wstring page(const JsonObject& object,const Scope& scope) {
        const auto action=get(object,L"selectAction",scope);
        if (!action || action.ValueType()!=JsonValueType::Object) return {};
        auto address=word(action.GetObject(),L"url",scope);
        return address.rfind(L"https://",0)==0?address:wstring();
    }
    // "60px" or "60". Nothing for a word, such as "auto".
    static std::optional<float> units(const wstring& text) {
        wchar_t* end=nullptr;
        const float number=wcstof(text.c_str(),&end);
        if (end==text.c_str() || !std::isfinite(number)) return {};
        return std::clamp(number,0.f,2000.f);
    }
    static Side side(const wstring& name) {
        return same(name,L"center")?Side::Middle:same(name,L"right") || same(name,L"bottom")?Side::End:Side::Start;
    }
    static float gap(const wstring& name) {
        static constexpr std::pair<PCWSTR,float> gaps[]={{L"none",0.f},{L"small",4.f},{L"medium",12.f},{L"large",20.f},{L"extraLarge",28.f},{L"padding",16.f}};
        for (const auto& [known,units]:gaps) if (same(name,known)) return units;
        return 8;
    }
    vector<Element> list(const JsonObject& object,const wchar_t* key,const Scope& scope) const {
        vector<Element> elements;
        const auto items=get(object,key,scope);
        if (!items || items.ValueType()!=JsonValueType::Array) return elements;
        for (const auto& item:items.GetArray()) {
            if (item.ValueType()!=JsonValueType::Object) continue;
            const auto description=item.GetObject();
            const auto add=[&](const Scope& own) {
                if (description.HasKey(L"$when") && !flag(description,L"$when",own)) return;
                if (auto element=read(description,own,wcscmp(key,L"columns")==0)) {
                    // https://learn.microsoft.com/windows/apps/develop/widgets/widget-header-customization
                    const auto condition=description.TryLookup(L"$when");
                    element->title=condition && condition.ValueType()==JsonValueType::String &&
                        std::wstring_view(condition.GetString()).find(L"$host.isHeaderSupported")!=std::wstring_view::npos;
                    elements.push_back(std::move(*element));
                }
            };
            // An element with a list of its own is repeated for each member of it.
            const auto data=get(description,L"$data",scope);
            if (!data) add(scope);
            else if (data.ValueType()!=JsonValueType::Array) add({data,scope.root,0,scope.host});
            else {
                int index=0;
                for (const auto& member:data.GetArray()) add({member,scope.root,index++,scope.host});
            }
        }
        return elements;
    }
    std::optional<Element> read(const JsonObject& object,const Scope& scope,bool column) const {
        if (object.HasKey(L"isVisible") && !flag(object,L"isVisible",scope)) return {};
        Element element;
        element.link=page(object,scope);
        element.spacing=gap(word(object,L"spacing",scope));
        element.line=flag(object,L"separator",scope);
        element.least=units(word(object,L"minHeight",scope)).value_or(0.f);
        element.grows=same(word(object,L"height",scope),L"stretch");
        element.across=side(word(object,L"horizontalAlignment",scope));
        element.down=side(word(object,L"verticalContentAlignment",scope));
        const auto style=word(object,L"style",scope);
        element.framed=!style.empty() && !same(style,L"default");
        const auto type=word(object,L"type",scope);
        if (column || same(type,L"Container")) {
            element.children=list(object,L"items",scope);
            if (column) readWidth(element,get(object,L"width",scope));
        } else if (same(type,L"ColumnSet")) {
            element.kind=Kind::Row;
            element.children=list(object,L"columns",scope);
        } else if (same(type,L"TextBlock")) {
            readText(element,object,scope);
            element.text=shown(word(object,L"text",scope));
        } else if (same(type,L"RichTextBlock")) {
            readRuns(element,object,scope);
        } else if (same(type,L"Image")) {
            readPicture(element,object,scope,style);
        } else return {};
        return element;
    }
    static void readWidth(Element& column,const IJsonValue& width) {
        const auto text=written(width);
        if (same(text,L"auto")) column.sizing=Width::Contents;
        else if (const auto number=units(text)) {
            column.sizing=text.size()>2 && same(text.substr(text.size()-2),L"px")?Width::Fixed:Width::Share;
            column.width=*number;
        } else column.width=1;
    }
    static void readText(Element& element,const JsonObject& object,const Scope& scope) {
        static constexpr std::pair<PCWSTR,float> sizes[]={{L"small",12.f},{L"medium",18.f},{L"large",20.f},{L"extraLarge",28.f}};
        static constexpr std::pair<PCWSTR,Tint> tints[]={{L"accent",Tint::Accent},{L"good",Tint::Good},{L"warning",Tint::Warning},{L"attention",Tint::Attention}};
        element.kind=Kind::Text;
        element.framed=false;
        const auto size=word(object,L"size",scope),color=word(object,L"color",scope);
        for (const auto& [name,units]:sizes) if (same(size,name)) element.size=units;
        for (const auto& [name,tint]:tints) if (same(color,name)) element.tint=tint;
        element.bold=same(word(object,L"weight",scope),L"bolder");
        element.subtle=flag(object,L"isSubtle",scope);
        element.wraps=flag(object,L"wrap",scope);
        element.lines=static_cast<int>(units(word(object,L"maxLines",scope)).value_or(0.f));
    }
    // Its texts follow each other on the same lines. They take the look of the first one.
    static void readRuns(Element& element,const JsonObject& object,const Scope& scope) {
        element.kind=Kind::Text;
        element.framed=false;
        const auto runs=get(object,L"inlines",scope);
        if (runs && runs.ValueType()==JsonValueType::Array) for (const auto& run:runs.GetArray()) {
            if (run.ValueType()==JsonValueType::Object) {
                if (element.text.empty()) readText(element,run.GetObject(),scope);
                element.text+=shown(word(run.GetObject(),L"text",scope));
            } else element.text+=shown(written(filled(run,scope)));
        }
        element.wraps=true;
    }
    static void readPicture(Element& element,const JsonObject& object,const Scope& scope,const wstring& style) {
        static constexpr std::pair<PCWSTR,float> sizes[]={{L"small",40.f},{L"medium",80.f},{L"large",160.f}};
        element.kind=Kind::Picture;
        element.framed=false;
        element.address=word(object,L"url",scope);
        element.width=units(word(object,L"width",scope)).value_or(0.f);
        element.height=units(word(object,L"height",scope)).value_or(0.f);
        element.round=same(style,L"person");
        if (element.width>0 || element.height>0) return;
        const auto size=word(object,L"size",scope);
        for (const auto& [name,units]:sizes) if (same(size,name)) element.width=units;
        element.fills=same(size,L"stretch");
    }
    Host host;
};

// The fonts are shared, as GDI+ prepares the letters again for each new one.
std::map<std::pair<float,bool>,std::unique_ptr<Font>> fonts;
const Font& font(const Element& text) {
    auto& kept=fonts[{text.size,text.bold}];
    if (!kept) kept=std::make_unique<Font>(text.bold?L"Segoe UI Semibold":L"Segoe UI",text.size,FontStyleRegular,UnitPixel);
    return *kept;
}
constexpr float lineHeight=1.33f; // Of Segoe UI, for a size of one.
constexpr float edge=14; // Around the card.
void setFormat(StringFormat& format,const Element& text) {
    unsigned flags=StringFormatFlagsLineLimit;
    if (!text.wraps) flags|=static_cast<unsigned>(StringFormatFlagsNoWrap);
    format.SetFormatFlags(static_cast<INT>(flags));
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetAlignment(text.across==Side::Middle?StringAlignmentCenter:text.across==Side::End?StringAlignmentFar:StringAlignmentNear);
}
// Measures the elements, then gives each one its place.
class Layout {
public:
    explicit Layout(const Card& shownCard) : card(shownCard) {}
    // The room that an element needs in this width.
    SizeF measure(const Element& element,float width) const {
        SizeF size;
        switch (element.kind) {
        case Kind::Text: size=text(element,width);break;
        case Kind::Picture: size=picture(element,width);break;
        case Kind::Row: size=row(element,width);break;
        case Kind::Stack: size=stack(element,width);break;
        }
        size.Height=std::max(size.Height,element.least);
        return size;
    }
    void place(const Element& element,const RectF& area) {
        if (element.kind==Kind::Text || element.kind==Kind::Picture || element.framed) {
            auto own=area;
            if (element.kind==Kind::Picture) {
                const auto size=picture(element,area.Width);
                own={area.X+(area.Width-size.Width)*part(element.across),area.Y,size.Width,size.Height};
            }
            shapes.push_back({&element,own,false});
        }
        if (element.kind==Kind::Row) placeRow(element,area);
        else if (element.kind==Kind::Stack) placeStack(element,area);
    }
    vector<Shape> shapes;
private:
    static float part(Side side) {return side==Side::Middle?.5f:side==Side::End?1.f:0.f;}
    SizeF text(const Element& element,float width) const {
        const float line=element.size*lineHeight;
        if (width<=0) return {0,line};
        StringFormat format(StringFormat::GenericTypographic());
        setFormat(format,element);
        RectF bounds;
        INT letters=0,lines=0;
        paper.MeasureString(element.text.c_str(),-1,&font(element),RectF(0,0,width,element.lines>0?static_cast<float>(element.lines)*line+1:10000.f),&format,&bounds,&letters,&lines);
        // A little more than measured: the letters are a little wider at some sizes of screen.
        return {std::min(width,std::ceil(bounds.Width*1.03f)+1),static_cast<float>(std::max(lines,1))*line};
    }
    SizeF picture(const Element& element,float width) const {
        // One that has not come keeps its place, one that cannot be shown has none.
        const auto found=card.pictures.find(element.address);
        auto* image=found==card.pictures.end()?nullptr:found->second.get();
        if (!image && found!=card.pictures.end()) return {};
        const float w=image?static_cast<float>(image->GetWidth()):0,h=image?static_cast<float>(image->GetHeight()):0;
        SizeF size{element.width,element.height};
        if (image && (size.Width<=0 || size.Height<=0)) {
            if (size.Width<=0) size.Width=size.Height>0?size.Height*w/h:element.fills?width:std::min(w,width);
            if (size.Height<=0) size.Height=size.Width*h/w;
        }
        if (size.Width>width && width>0) {
            // A picture without a height of its own keeps its proportions.
            if (element.height<=0) size.Height*=width/size.Width;
            size.Width=width;
        }
        return size;
    }
    vector<float> widths(const Element& element,float width) const {
        vector<float> result;
        float left=width,shares=0;
        for (const auto& column:element.children) {
            if (!result.empty()) left-=column.spacing;
            result.push_back(column.sizing==Width::Fixed?column.width:0);
            left-=result.back();
            if (column.sizing==Width::Share) shares+=column.width;
        }
        left=std::max(left,0.f);
        for (size_t i=0;i<result.size();++i) if (element.children[i].sizing==Width::Contents) {
            result[i]=std::min(left,measure(element.children[i],left).Width);
            left-=result[i];
        }
        if (shares>0) for (size_t i=0;i<result.size();++i)
            if (element.children[i].sizing==Width::Share) result[i]=left*element.children[i].width/shares;
        return result;
    }
    SizeF row(const Element& element,float width) const {
        const auto columns=widths(element,width);
        SizeF size;
        for (size_t i=0;i<columns.size();++i) {
            const auto needed=measure(element.children[i],columns[i]);
            size.Width+=(element.children[i].sizing==Width::Share?needed.Width:columns[i])+(i?element.children[i].spacing:0);
            size.Height=std::max(size.Height,needed.Height);
        }
        return size;
    }
    SizeF stack(const Element& element,float width) const {
        SizeF size;
        for (size_t i=0;i<element.children.size();++i) {
            const auto needed=measure(element.children[i],width);
            size.Width=std::max(size.Width,needed.Width);
            size.Height+=needed.Height+(i?element.children[i].spacing:0);
        }
        return size;
    }
    void placeRow(const Element& element,const RectF& area) {
        const auto columns=widths(element,area.Width);
        float used=0;
        for (size_t i=0;i<columns.size();++i) used+=columns[i]+(i?element.children[i].spacing:0);
        float x=area.X+std::max(0.f,area.Width-used)*part(element.across);
        for (size_t i=0;i<columns.size();++i) {
            const auto& column=element.children[i];
            if (i) {
                if (column.line) shapes.push_back({&column,{x+column.spacing/2,area.Y,1,area.Height},true});
                x+=column.spacing;
            }
            place(column,{x,area.Y,columns[i],area.Height});
            x+=columns[i];
        }
    }
    void placeStack(const Element& element,const RectF& area) {
        vector<float> heights;
        float left=area.Height;
        int growing=0;
        for (const auto& child:element.children) {
            if (!heights.empty()) left-=child.spacing;
            heights.push_back(measure(child,area.Width).Height);
            left-=heights.back();
            if (child.grows) ++growing;
        }
        left=std::max(left,0.f);
        float y=area.Y+(growing?0:left*part(element.down));
        for (size_t i=0;i<heights.size();++i) {
            const auto& child=element.children[i];
            if (i) {
                if (child.line) shapes.push_back({&child,{area.X,y+child.spacing/2,area.Width,1},true});
                y+=child.spacing;
            }
            if (child.grows) heights[i]+=left/static_cast<float>(growing);
            place(child,{area.X,y,area.Width,heights[i]});
            y+=heights[i];
        }
    }
    const Card& card;
    // Texts are measured without a screen, so that a card has one layout for all of them.
    mutable Bitmap sheet{1,1,PixelFormat32bppPARGB};
    mutable Graphics paper{&sheet};
};
// A widget is 300 units wide. The tile gives it at least that, and the height it is made for. A
// card that needs more shrinks further, and is cut in the end.
void arrange(const Card& card,const SizeF& room) {
    if (card.scale>0 && card.room.Equals(room)) return;
    float scale=std::min(room.Height/card.height,room.Width/300);
    const float smallest=scale*.7f;
    Layout layout(card);
    for (;;scale*=.95f) {
        const RectF area(edge,edge,room.Width/scale-2*edge,room.Height/scale-2*edge);
        if (layout.measure(card.body,area.Width).Height>area.Height && scale>smallest) continue;
        layout.place(card.body,area);
        break;
    }
    card.shapes=std::move(layout.shapes);
    card.room=room;
    card.scale=scale;
}
Color color(const Element& element,bool light) {
    // For a light and for a dark ground, as Windows 11 has them.
    static constexpr std::pair<ARGB,ARGB> colors[]={{0xff11151c,0xffffffff},{0xff005fb8,0xff60cdff},{0xff0f7b0f,0xff6ccb5f},{0xff9d5d00,0xfffce100},{0xffc42b1c,0xffff99a4}};
    const auto& both=colors[static_cast<size_t>(element.tint)];
    const Color full(light?both.first:both.second);
    return element.subtle?Color(200,full.GetR(),full.GetG(),full.GetB()):full;
}
// A picture fills its place, whatever its proportions: what goes past it is cut.
void drawPicture(Graphics& g,const Shape& shape,Bitmap& image) {
    const auto& area=shape.area;
    const float w=static_cast<float>(image.GetWidth()),h=static_cast<float>(image.GetHeight());
    if (area.Width<=0 || area.Height<=0 || w<=0 || h<=0) return;
    const float ratio=std::max(area.Width/w,area.Height/h);
    const RectF part((w-area.Width/ratio)/2,(h-area.Height/ratio)/2,area.Width/ratio,area.Height/ratio);
    ImageAttributes edges;
    edges.SetWrapMode(WrapModeTileFlipXY);
    if (!shape.element->round) {
        g.DrawImage(&image,area,part.X,part.Y,part.Width,part.Height,UnitPixel,&edges);
        return;
    }
    // A clip would leave its edge jagged. A brush does not.
    TextureBrush brush(&image,part,&edges);
    brush.TranslateTransform(area.X,area.Y);
    brush.ScaleTransform(ratio,ratio);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.FillEllipse(&brush,area);
}
}

Element read(const wstring& pattern,const wstring& data,const Host& host) {
    IJsonValue values=JsonObject();
    if (!data.empty()) values=JsonValue::Parse(data);
    return Reader(host).card(JsonObject::Parse(pattern),values);
}
std::set<wstring> addresses(const Element& element) {
    std::set<wstring> all;
    if (element.kind==Kind::Picture && !element.address.empty()) all.insert(element.address);
    for (const auto& child:element.children) all.merge(addresses(child));
    return all;
}
wstring link(const Element& element) {
    if (!element.link.empty()) return element.link;
    for (const auto& child:element.children) if (auto inside=link(child);!inside.empty()) return inside;
    return {};
}
void draw(Graphics& g,const Card& card,const RectF& area,bool pictures,bool texts) {
    if (area.Width<=0 || area.Height<=0) return;
    arrange(card,{area.Width,area.Height});
    const auto state=g.Save();
    g.TranslateTransform(area.X,area.Y);
    g.ScaleTransform(card.scale,card.scale);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    for (const auto& shape:card.shapes) {
        const auto& element=*shape.element;
        if (shape.line || element.framed) {
            SolidBrush fill(card.light?Color(shape.line?40:16,0,0,0):Color(shape.line?60:26,255,255,255));
            if (pictures) g.FillRectangle(&fill,shape.area);
        } else if (element.kind==Kind::Text) {
            if (!texts) continue;
            StringFormat format(StringFormat::GenericTypographic());
            setFormat(format,element);
            SolidBrush brush(color(element,card.light));
            // One more unit of height, or the last line can be left out.
            auto place=shape.area;
            place.Height+=1;
            g.DrawString(element.text.c_str(),-1,&font(element),place,&format,&brush);
        } else if (pictures) {
            const auto found=card.pictures.find(element.address);
            if (found!=card.pictures.end() && found->second) drawPicture(g,shape,*found->second);
        }
    }
    g.Restore(state);
}
vector<Line> summary(const Element& element) {
    vector<Line> lines;
    if (element.kind==Kind::Text) {
        // An accent marks a link, which leads to more but says nothing.
        if (element.tint!=Tint::Accent && element.text.find_first_not_of(L" \t\r\n\xa0")!=wstring::npos) lines.push_back({element});
        return lines;
    }
    vector<vector<Line>> parts;
    for (const auto& child:element.children) if (auto part=summary(child);!part.empty()) parts.push_back(std::move(part));
    const bool table=element.kind==Kind::Row && parts.size()>1 &&
        std::all_of(parts.begin(),parts.end(),[&](const auto& part) {return part.size()==parts.front().size();});
    // Two sides around what they share, such as the teams of a match: both come first.
    if (!table && element.kind==Kind::Row && parts.size()==3 && parts[0].size()==parts[2].size()) std::swap(parts[1],parts[2]);
    for (auto& part:parts) {
        if (!table) lines.insert(lines.end(),std::make_move_iterator(part.begin()),std::make_move_iterator(part.end()));
        else if (lines.empty()) lines.push_back(std::move(part.front())); // The lines below only give details.
        else lines.front().insert(lines.front().end(),part.front().begin(),part.front().end());
    }
    if (element.title) for (auto& line:lines) line.front().title=true;
    return lines;
}
void write(Graphics& g,const vector<Line>& lines,const RectF& place,float zoom,bool light,bool centered) {
    const auto before=g.Save();
    g.ScaleTransform(zoom,zoom);
    const RectF area(place.X/zoom,place.Y/zoom,place.Width/zoom,place.Height/zoom);
    struct Placed {
        const Line* line;
        float y,height,figure; // The width of the last text of a line that has several.
    };
    vector<Placed> placed;
    float y=0;
    const auto measured=[&g](const Element& text,float width,int most) {
        StringFormat format(StringFormat::GenericTypographic());
        setFormat(format,text);
        RectF bounds;
        g.MeasureString(text.text.c_str(),-1,&font(text),{0,0,width,static_cast<float>(most)*text.size*lineHeight+1},&format,&bounds);
        return bounds;
    };
    for (const auto& line:lines) {
        const bool several=line.size()>1;
        auto first=line.front();
        first.wraps=!several;
        // A few texts can be longer than those of a list, in the room that is left.
        const int rows=std::min(several?1:lines.size()<3?4:2,static_cast<int>((area.Height+1-y)/(first.size*lineHeight)));
        if (rows<1) break;
        const float height=measured(first,area.Width,rows).Height;
        placed.push_back({&line,y,height,several?std::min(area.Width*.6f,measured(line.back(),area.Width,1).Width+1):0});
        y+=height+3;
    }
    // In the middle of the height, unless they stand under the icon.
    const float top=area.Y+(centered?0:std::max(0.f,(area.Height-y+3)/2));
    for (const auto& [line,down,height,figure]:placed) {
        const auto one=[&](Element text,const RectF& where,Side side) {
            text.across=side;
            text.wraps=line->size()==1;
            StringFormat format(StringFormat::GenericTypographic());
            setFormat(format,text);
            SolidBrush brush(color(text,light));
            g.DrawString(text.text.c_str(),-1,&font(text),where,&format,&brush);
        };
        const RectF row(area.X,top+down,area.Width,height+1);
        if (figure<=0) {one(line->front(),row,centered?Side::Middle:Side::Start);continue;}
        one(line->front(),{row.X,row.Y,row.Width-figure-6,row.Height},Side::Start);
        one(line->back(),{row.GetRight()-figure,row.Y,figure,row.Height},Side::End);
    }
    g.Restore(before);
}
void releaseFonts() {fonts.clear();}
}
