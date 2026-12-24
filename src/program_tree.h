#pragma once
#include "view.h"
#include <cmath>

namespace tis::programs {

// Fold a leading accent for the alphabet index without changing the displayed name.
inline wstring initial(const wstring& name) {
    if (name.empty()) return L"#";
    wchar_t letter[8]{};
    if (!FoldStringW(MAP_COMPOSITE,name.data(),1,letter,8)) letter[0]=name[0];
    CharUpperBuffW(letter,1);
    WORD type{};
    GetStringTypeW(CT_CTYPE1,letter,1,&type);
    if (type&C1_DIGIT) return L"0–9";
    return (type&C1_ALPHA)?wstring(1,letter[0]):L"#";
}

struct TreeRow {
    wstring key,title;
    int depth=0;
    App app;
    bool section() const {return depth<0;}
    bool folder() const {return depth>=0 && app.id.empty();}
};
struct Branch {
    TreeRow row;
    vector<Branch> children;
};

struct Tree {
    static constexpr int outside=-1,header=-2,inside=-3;
    static constexpr float step=40,top=64;
    RectF panel{};
    vector<Branch> roots;
    vector<TreeRow> rows;
    Ids expanded;
    vector<int> sections;
    int first=0,capacity=1,selected=outside,hovered=outside;
    bool index=false;
    wstring pressedKey;

    explicit Tree(const Gdiplus::SizeF& size)
        : panel(50,0,std::min(382.f,size.Width-50),size.Height) {
        capacity=std::max(1,static_cast<int>((size.Height-top-8)/step));
    }
    int count() const {return static_cast<int>(rows.size());}
    int end() const {return std::min(first+capacity,count());}
    RectF row(int i) const {
        return {panel.X+8,top+step*static_cast<float>(i-first),panel.Width-20,step};
    }
    RectF letter(int i) const {
        const auto lines=std::max(size_t{1},(sections.size()+5)/6);
        const float span=std::min((panel.Width-24)/6,(panel.Height-top-8)/static_cast<float>(lines));
        const int line=i/6;
        return {panel.X+12+span*static_cast<float>(i%6),top+span*static_cast<float>(line),span-4,span-4};
    }
    int at(const Gdiplus::PointF& p) const {
        if (!panel.Contains(p)) return outside;
        if (p.Y<top) return header;
        if (index) {
            for (int i=0;i<static_cast<int>(sections.size());++i) if (letter(i).Contains(p)) return sections[i];
        } else {
            for (int i=first;i<end();++i) if (row(i).Contains(p)) return i;
        }
        return inside;
    }
    void select(int pos) {
        if (!count()) {selected=outside;first=0;return;}
        selected=std::clamp(pos,0,count()-1);
        first=std::clamp(first,selected-capacity+1,selected);
        first=std::clamp(first,0,std::max(0,count()-capacity));
        hovered=outside;
    }
    void scroll(int delta) {
        first=std::clamp(first+delta,0,std::max(0,count()-capacity));
        if (selected<first || selected>=end()) selected=outside;
        hovered=outside;
    }
    void flatten(const vector<Branch>& level) {
        for (const auto& entry:level) {
            if (!entry.row.depth) {
                const auto group=initial(entry.row.title);
                if (sections.empty() || rows[sections.back()].title!=group) {
                    sections.push_back(count());
                    rows.push_back({L"#"+group,group,-1,{}});
                }
            }
            rows.push_back(entry.row);
            if (entry.row.folder() && expanded.count(entry.row.key)) flatten(entry.children);
        }
    }
    void rebuild() {
        const auto key=selected>=0?rows[selected].key:wstring{};
        rows.clear();sections.clear();
        flatten(roots);
        const auto it=std::find_if(rows.begin(),rows.end(),[&](const TreeRow& item){return same(key,item.key);});
        selected=outside;
        scroll(0);
        if (it!=rows.end()) select(static_cast<int>(it-rows.begin()));
        if (sections.empty()) index=false;
    }
    static void sortLevel(vector<Branch>& level) {
        std::sort(level.begin(),level.end(),[](const Branch& a,const Branch& b) {
            const auto& left=a.row.title;
            const auto& right=b.row.title;
            if (!a.row.depth) {
                auto x=initial(left),y=initial(right);
                if (x!=y) return x<y;
            }
            const auto order=CompareStringEx(LOCALE_NAME_USER_DEFAULT,NORM_IGNORECASE|SORT_DIGITSASNUMBERS,
                left.c_str(),-1,right.c_str(),-1,nullptr,nullptr,0);
            if (order==CSTR_EQUAL) return Insensitive{}(a.row.key,b.row.key);
            return order==CSTR_LESS_THAN;
        });
        for (auto& entry:level) if (!entry.children.empty()) sortLevel(entry.children);
    }
    void load(const ProgramCatalog& data) {
        roots.clear();
        for (const auto& app:data.apps) {
            auto* level=&roots;
            int depth=0;
            wstring path;
            const auto parents=data.folders.find(app.id);
            if (parents!=data.folders.end()) for (const auto& name:parents->second) {
                path+=L"\\"+name;
                auto it=std::find_if(level->begin(),level->end(),[&](const Branch& b) {
                    return b.row.folder() && same(b.row.title,name);
                });
                if (it==level->end()) {
                    level->push_back({{path,name,depth,{}},{}});
                    it=level->end()-1;
                }
                level=&it->children;
                ++depth;
            }
            level->push_back({{L"@"+app.id,app.name,depth,app},{}});
        }
        sortLevel(roots);
        rebuild();
    }
    void toggle(int i) {
        select(i);
        const auto& item=rows[i];
        if (item.section()) {
            index=!index;
            if (!index) {
                first=std::min(i,std::max(0,count()-capacity));
                select(i+1);
            }
        } else if (item.folder()) {
            const bool opened=expanded.insert(item.key).second;
            if (!opened) expanded.erase(item.key);
            rebuild();
            if (opened && selected+1>=end() && capacity>1) scroll(1);
        }
    }
    void parent() {
        if (selected<0) return;
        const auto& item=rows[selected];
        if (item.folder() && expanded.count(item.key)) {toggle(selected);return;}
        if (item.depth>0) {
            int p=selected-1;
            while (p>=0 && rows[p].depth>=item.depth) --p;
            if (p>=0) select(p);
        }
    }
};
}
