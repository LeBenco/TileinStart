#pragma once
#include "view.h"
#include <cmath>
#include <iterator>
#include <string_view>

namespace tis {

// Both fields use the native single-line editor, including keyboard layout,
// selection, clipboard, and caret handling.
struct TextField {
    HWND field{};
    HFONT font{};
    TextField()=default;
    TextField(const TextField&)=delete;
    TextField& operator=(const TextField&)=delete;
    ~TextField() {
        if (field) DestroyWindow(field);
        if (font) DeleteObject(font);
    }
    struct Style {int size;unsigned limit;};
    bool create(HWND parent,PCWSTR initial,float scale,const RectF& r,Style style) {
        auto px=[scale](float v) {return static_cast<int>(std::lround(v*scale));};
        field=CreateWindowExW(0,L"EDIT",initial,WS_CHILD|ES_AUTOHSCROLL,
            px(r.X),px(r.Y),px(r.Width),px(r.Height),parent,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!field) return false;
        font=CreateFontW(-px(static_cast<float>(style.size)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if (font) SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
        centerEdit(field);
        SendMessageW(field,EM_SETLIMITTEXT,style.limit,0);
        return true;
    }
    wstring text() const {
        wstring s(static_cast<size_t>(GetWindowTextLengthW(field))+1,0);
        s.resize(GetWindowTextW(field,s.data(),static_cast<int>(s.size())));
        return s;
    }
};

namespace programs {
inline int find(std::wstring_view text,const wstring& part) {
    if (text.empty()) return -1;
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE|NORM_IGNORENONSPACE,
        text.data(),static_cast<int>(text.size()),part.c_str(),-1,nullptr,nullptr,nullptr,0);
}

// Avoid matches on shared directory names and package publisher suffixes.
inline std::wstring_view alias(std::wstring_view id) {
    const auto slash=id.find_last_of(L"\\/");
    if (slash!=id.npos) {
        const auto file=id.substr(slash+1);
        return file.substr(0,file.rfind(L'.'));
    }
    const auto bang=id.find(L'!');
    if (bang!=id.npos) return id.substr(0,std::min(bang,id.rfind(L'_',bang)));
    return id;
}

// A complete display name or prefix wins over words in any order. Shell
// identifiers also allow an English or executable name on a localized system.
inline vector<App> match(const vector<App>& apps,const wstring& query) {
    const auto first=query.find_first_not_of(L" \t");
    if (first==wstring::npos) return {};
    const auto phrase=query.substr(first,query.find_last_not_of(L" \t")-first+1);
    vector<wstring> words;
    for (size_t i=0;i<phrase.size();) {
        auto end=phrase.find_first_of(L" \t",i);
        words.push_back(phrase.substr(i,end-i));
        i=phrase.find_first_not_of(L" \t",end);
    }
    struct Match {const App* app;int rank;};
    vector<Match> matches;
    for (const auto& app:apps) {
        const int pos=find(app.name,phrase);
        int score=pos==0?(app.name.size()==phrase.size()?0:1):2;
        if (pos<0) {
            score=3;
            for (const auto& word:words) {
                if (words.size()>1 && find(app.name,word)>=0) continue;
                if (word.size()<3 || find(alias(app.id),word)<0) {score=-1;break;}
                score=4;
            }
        }
        if (score>=0) matches.push_back({&app,score});
    }
    std::sort(matches.begin(),matches.end(),[](const Match& a,const Match& b) {
        if (a.rank!=b.rank) return a.rank<b.rank;
        if (same(a.app->name,b.app->name)) return Insensitive{}(a.app->id,b.app->id);
        return Insensitive{}(a.app->name,b.app->name);
    });
    vector<App> results;
    results.reserve(matches.size());
    std::transform(matches.begin(),matches.end(),std::back_inserter(results),
        [](const Match& entry){return *entry.app;});
    return results;
}

struct Search : TextField {
    static constexpr float step=52;
    static constexpr int outside=-1,clear=-2,inside=-3;
    RectF card{};
    vector<App> rows;
    int capacity=1,first=0,selected=0,hovered=outside;
    bool navigated=false;
    wstring pressedId;

    explicit Search(const Gdiplus::SizeF& viewport) {
        const auto width=viewport.Width,height=viewport.Height;
        const float span=std::min(640.f,width-32);
        const float top=std::clamp(height*.08f,16.f,76.f);
        card={(width-span)/2,top,span,0};
        capacity=std::clamp(static_cast<int>((height-top-128)/step),1,12);
    }
    int count() const {return static_cast<int>(rows.size());}
    int end() const {return std::min(first+capacity,count());}
    RectF input() const {return {card.X+54,card.Y+15,card.Width-112,28};}
    RectF closeBox() const {return {card.GetRight()-52,card.Y+6,44,44};}
    RectF row(int i) const {
        return {card.X+10,card.Y+100+static_cast<float>(i-first)*step,card.Width-20,step};
    }
    int at(const Gdiplus::PointF& p) const {
        if (!card.Contains(p)) return outside;
        if (closeBox().Contains(p)) return clear;
        for (int i=first;i<end();++i) if (row(i).Contains(p)) return i;
        return inside;
    }
    void select(int item) {
        navigated=true;
        selected=std::clamp(item,0,std::max(0,count()-1));
        first=std::clamp(first,selected-capacity+1,selected);
        first=std::clamp(first,0,std::max(0,count()-capacity));
        hovered=outside;
    }
    // "more" follows the applications: results of another kind, already in order.
    void filter(const vector<App>& apps,const wstring& query,bool keepSelection,const vector<App>& more={}) {
        // A better match can arrive later. Only preserve an explicit choice.
        const auto id=keepSelection && navigated && !rows.empty()?rows[selected].id:wstring{};
        rows=match(apps,query);
        for (const auto& extra:more) {
            // A bare registered name already has a pinnable application row.
            // Keep explicit commands with arguments and full paths.
            if (isCommand(extra) && !extra.link.empty() &&
                std::any_of(rows.begin(),rows.end(),[&](const App& app) {
                    return same(app.link,extra.link) && same(app.name,extra.name);
                })) continue;
            rows.push_back(extra);
        }
        auto it=rows.end();
        if (!id.empty()) {
            it=std::find_if(rows.begin(),rows.end(),[&id](const App& app){return same(app.id,id);});
        }
        select(it==rows.end()?0:static_cast<int>(it-rows.begin()));
        navigated=it!=rows.end();
        card.Height=110+step*static_cast<float>(std::clamp(count(),1,capacity));
    }
};
}
}
