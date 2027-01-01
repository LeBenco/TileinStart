#include "model.h"
#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <propkey.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <fstream>
#include <iterator>
#include <utility>

namespace tis {
using namespace winrt::Windows::Data::Json;
using winrt::hstring;
using winrt::com_ptr;
bool Insensitive::operator()(const wstring& a, const wstring& b) const {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
}
bool same(const wstring& a, const wstring& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
wstring expanded(const wstring& path) {
    DWORD count = ExpandEnvironmentStringsW(path.c_str(),nullptr,0);
    wstring out(count,0);
    if (!count || ExpandEnvironmentStringsW(path.c_str(),out.data(),count)!=count) return path;
    out.resize(count-1);
    return out;
}
static wstring property(IShellItem2* item, const PROPERTYKEY& key) {
    PWSTR s = nullptr;
    if (FAILED(item->GetString(key,&s)) || !s) return {};
    wstring result(s);
    CoTaskMemFree(s);
    return result;
}
App resolveLink(const wstring& path, const vector<App>& catalog) {
    auto link = expanded(path);
    wstring id;
    com_ptr<IShellItem2> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(link.c_str(),nullptr,IID_PPV_ARGS(item.put()))))
        id = property(item.get(),PKEY_AppUserModel_ID);
    for (auto& app : catalog)
        if ((!id.empty() && same(id,app.id)) || same(link,app.link))
            return {app.id,app.name,link};
    return {id.empty()? L"file:"+link : id,fs::path(link).stem().wstring(),link};
}
static wstring str(const JsonObject& o, const wchar_t* key) {
    return std::wstring(o.GetNamedString(key,L"").c_str());
}
// Earlier versions could import a pin before its package was installed.
// Its name was then derived from its identifier.
static wstring fallbackName(const wstring& id) {
    if (id.find(L'!')==wstring::npos) return id;
    auto stem=id.substr(0,id.find(L'_'));
    auto dot=stem.find(L'.');
    if (dot!=wstring::npos && dot+1<stem.size()) stem.erase(0,dot+1);
    if (stem.size()>7 && stem.compare(stem.size()-7,7,L"Desktop")==0) stem.resize(stem.size()-7);
    return stem.empty()?id:stem;
}
int Layout::index(const wstring& name) const {
    for (int i=0; i<(int)groups.size(); ++i) if (same(groups[i].name,name)) return i;
    return -1;
}
Tile* Layout::find(const wstring& id) {
    for (auto& group : groups) for (auto& tile : group.tiles) {
        if (same(tile.app.id,id)) return &tile;
        for (auto& child : tile.children) if (same(child.app.id,id)) return &child;
    }
    return nullptr;
}
const Tile* Layout::holder(const wstring& id) const {
    for (const auto& group : groups) for (const auto& tile : group.tiles) {
        const auto& all=tile.children;
        if (std::any_of(all.begin(),all.end(),[&](const Tile& child){return same(child.app.id,id);})) return &tile;
    }
    return nullptr;
}
bool Layout::add(size_t group, const App& app) {
    if (app.id.empty() || find(app.id)) return false;
    auto& tiles=groups.at(group).tiles;
    tiles.push_back(newTile(app));
    return true;
}
bool Layout::sync(const vector<App>& apps, const Ids* knownUnpinned) {
    Ids next;
    bool changed = !initialized;
    auto name = initialized ? L"New" : L"Pinned";
    int dest = index(name);
    for (auto& app : apps) {
        if (app.id.empty() || !next.insert(app.id).second) continue;
        if (auto t=find(app.id)) {
            if (!app.link.empty() && !same(app.link,t->app.link)) { t->app.link=app.link; changed=true; }
            if (t->app.name!=app.name && app.name!=fallbackName(app.id)) {
                if (t->title==t->app.name) t->title=app.name;
                t->app.name=app.name;
                changed=true;
            }
            continue;
        }
        // A local removal survives until an unpin and a subsequent new pin are observed.
        if (previous.count(app.id)) continue;
        if (dest<0) {
            dest=initialized?static_cast<int>(groups.size()):0;
            groups.insert(groups.begin()+dest,Group{name,{}});
        }
        changed |= add(dest,app);
    }
    // Shell menus give only partial coverage. A missing verb or item is not an unpin.
    if (knownUnpinned) {
        for (const auto& id : previous)
            if (!knownUnpinned->count(id)) next.insert(id);
    }
    initialized=true;
    changed |= next != previous;
    previous=std::move(next);
    return changed;
}
void Layout::eraseEmptyGroup(size_t group) {
    if (!groups.at(group).tiles.empty()) return;
    // Only the affected group disappears. Its successor inherits the column.
    const bool start=groups[group].columnBreak;
    groups.erase(groups.begin()+static_cast<vector<Group>::difference_type>(group));
    if (group<groups.size() && (!group || start)) groups[group].columnBreak=group!=0;
}
void Layout::remove(size_t group,const wstring& appId) {
    auto& tiles=groups.at(group).tiles;
    auto it=std::find_if(tiles.begin(),tiles.end(),[&](const Tile& tile){return same(tile.app.id,appId);});
    if (it==tiles.end()) {
        for (size_t i=0;i<tiles.size();++i) {
            const auto& all=tiles[i].children;
            const auto child=std::find_if(all.begin(),all.end(),[&](const Tile& tile){return same(tile.app.id,appId);});
            if (child==all.end()) continue;
            take(group,i,static_cast<size_t>(child-all.begin()));
            return;
        }
        return;
    }
    // The tiles after it close up. The empty places before it stay where they are.
    if (it+1!=tiles.end()) (it+1)->skip+=it->skip;
    tiles.erase(it);
    eraseEmptyGroup(group);
}
void Tile::tidy() {
    sections.erase(std::remove_if(sections.begin(),sections.end(),[](const Section& s){return s.count<=0;}),sections.end());
    if (sections.size()!=1) return;
    sections.front().position={};
    if (untitled(sections.front().name)) sections.clear();
}
// Dropping onto a tile creates a folder in its place. An existing folder
// receives the tile at the end.
void Layout::merge(size_t from,size_t i,size_t to,size_t onto) {
    auto& source=groups.at(from).tiles;
    auto& target=groups.at(to).tiles.at(onto);
    if (&source.at(i)==&target || source[i].folder()) return;
    if (!target.folder()) {
        Tile folder;
        for (int n=1;folder.app.id.empty() || find(folder.app.id);++n) folder.app.id=L"folder:"+std::to_wstring(n);
        // The folder stands where the tile stood.
        folder.skip=std::exchange(target.skip,0);
        folder.children.push_back(std::move(target));
        target=std::move(folder);
    }
    if (i+1<source.size()) source[i+1].skip+=source[i].skip;
    source[i].skip=0;
    target.children.push_back(std::move(source[i]));
    if (!target.sections.empty()) ++target.sections.back().count;
    source.erase(source.begin()+static_cast<vector<Tile>::difference_type>(i));
    eraseEmptyGroup(from);
}
namespace {
vector<const StartTile*> readingOrder(const vector<StartTile>& tiles) {
    vector<const StartTile*> order;
    order.reserve(tiles.size());
    for (const auto& tile:tiles) order.push_back(&tile);
    std::stable_sort(order.begin(),order.end(),[](const StartTile* a,const StartTile* b) {
        return a->row!=b->row?a->row<b->row:a->column<b->column;
    });
    return order;
}
// Windows counts in cells, and a place of this menu is two cells each way: a medium tile takes
// one place, a wide one two places across, a large one two each way. A small tile, of one
// cell, takes one place too.
void resize(Tile& tile,const StartTile& source) {
    tile.width=std::clamp(source.width/2,1,largestSpan);
    tile.height=std::clamp(source.height/2,1,largestSpan);
}
// Adds one Windows tile at the end of the group, or a folder with the tiles it holds. Each
// keeps the size it has in Windows. A folder left with a single tile is that tile. False when
// nothing new was added.
bool adoptTile(Layout& layout,size_t group,const StartTile& source,int across) {
    auto& tiles=layout.groups.at(group).tiles;
    const size_t at=tiles.size();
    if (source.tiles.empty()) {
        if (!layout.add(group,source.app)) return false;
        layout.previous.insert(source.app.id);
        resize(tiles.back(),source);
        return true;
    }
    // In an open folder the rows are as long as in the menu. A Windows row that stops early
    // is kept: the next tile starts a row.
    vector<bool> early;
    int row=0,filled=0;
    for (const auto* child:readingOrder(source.tiles)) {
        if (!child->tiles.empty() || !layout.add(group,child->app)) continue;
        layout.previous.insert(child->app.id);
        resize(tiles.back(),*child);
        const int wide=spanOf(tiles.back(),across).across;
        const bool starts=!early.empty() && child->row!=row && filled<across;
        if (starts || filled+wide>across) filled=0;
        early.push_back(starts);
        row=child->row;
        filled+=wide;
        if (tiles.size()>at+1) layout.merge(group,at+1,group,at);
    }
    if (tiles.size()==at) return false;
    auto& folder=tiles[at];
    // What stands for the folder has the size of the folder in Windows.
    resize(folder,source);
    if (folder.folder()) {
        folder.title=source.name;
        for (size_t i=0;i<folder.children.size();++i) folder.children[i].newRow=early[i];
    }
    return true;
}
}
void Layout::adopt(const vector<StartGroup>& list) {
    const int across=std::max(1,style.columns);
    for (const auto& source:list) {
        // A group needs a name of its own to be saved and read again. Windows allows a group
        // without a name, and two groups with the same one.
        const wstring base=source.name.empty()?noTitle:source.name;
        wstring name=base;
        for (int n=2;index(name)>=0;++n) name=base+L" "+std::to_wstring(n);
        groups.push_back(Group{name,{}});
        groups.back().column=source.column;
        const size_t group=groups.size()-1;
        const auto order=readingOrder(source.tiles);
        // The places can be kept when every tile of the group stands on whole places of this
        // menu, even cells each way, and inside one of its rows. Otherwise, with a small tile
        // or a group wider than the rows here, the tiles follow each other.
        bool exact=true;
        std::set<int> reached; // The rows of places that a tile reaches.
        for (size_t i=0;i<order.size() && exact;++i) {
            const auto& tile=*order[i];
            exact=tile.width>=2 && tile.height>=2 && tile.width%2==0 && tile.height%2==0 &&
                  tile.width/2<=largestSpan && tile.height/2<=largestSpan &&
                  tile.row>=0 && tile.column>=0 && tile.row%2==0 && tile.column%2==0 &&
                  tile.column/2+tile.width/2<=across && (!i || tile.row!=order[i-1]->row || tile.column!=order[i-1]->column);
            for (int row=0;row<tile.height/2;++row) reached.insert(tile.row/2+row);
        }
        int next=0;
        for (const auto* tile:order) {
            const size_t at=groups[group].tiles.size();
            if (!adoptTile(*this,group,*tile,across) || !exact) continue;
            // Rows that no tile reaches take no room in this menu.
            const int line=static_cast<int>(std::distance(reached.begin(),reached.find(tile->row/2)));
            const int place=line*across+tile->column/2;
            groups[group].tiles[at].skip=place-next;
            next=place+1;
        }
        eraseEmptyGroup(group);
    }
}
// A folder left with a single tile becomes that tile again.
Tile Layout::take(size_t group,size_t folder,size_t child) {
    auto& tile=groups.at(group).tiles.at(folder);
    Tile taken=std::move(tile.children.at(child));
    tile.children.erase(tile.children.begin()+static_cast<vector<Tile>::difference_type>(child));
    size_t end=0;
    for (auto& section:tile.sections) {
        end+=static_cast<size_t>(section.count);
        if (child>=end) continue;
        --section.count;
        --end;
        break;
    }
    if (tile.sections.empty()) end=tile.children.size();
    tile.tidy();
    // The next tile of the row takes over its start.
    if (taken.newRow && child<end) tile.children[child].newRow=true;
    taken.newRow=false;
    if (!tile.children.empty()) tile.children.front().newRow=false;
    if (tile.children.size()==1) {
        Tile last=std::move(tile.children.front());
        last.skip=tile.skip;
        tile=std::move(last);
    }
    return taken;
}
void Layout::dissolve(size_t group,size_t folder) {
    auto& tiles=groups.at(group).tiles;
    auto children=std::move(tiles.at(folder).children);
    for (auto& child:children) child.newRow=false;
    children.front().skip=tiles[folder].skip; // The first one takes the place of the folder.
    const auto at=tiles.erase(tiles.begin()+static_cast<vector<Tile>::difference_type>(folder));
    tiles.insert(at,std::make_move_iterator(children.begin()),std::make_move_iterator(children.end()));
}
void Layout::move(size_t from,size_t i,size_t to,size_t before) {
    auto& a=groups.at(from).tiles;
    auto& b=groups.at(to).tiles;
    Tile t=std::move(a.at(i));
    a.erase(a.begin()+i);
    // The tiles after it close up. The empty places before it stay where they are.
    if (i<a.size()) a[i].skip+=t.skip;
    t.skip=0;
    if (from==to && before>i) --before;
    before=std::min(before,b.size());
    // It takes the place of the tile it comes before, which moves on by one.
    if (before<b.size()) std::swap(t.skip,b[before].skip);
    b.insert(b.begin()+before,std::move(t));
    if (from!=to) eraseEmptyGroup(from);
}
static void put(JsonObject& o, const wchar_t* key, const wstring& s) {
    o.SetNamedValue(key,JsonValue::CreateStringValue(s));
}
static void num(JsonObject& o, const wchar_t* key, int n) {
    o.SetNamedValue(key,JsonValue::CreateNumberValue(n));
}
wstring readText(const fs::path& path) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    auto n = file.tellg();
    if (n<=0 || n>32*1024*1024) throw std::runtime_error("empty or oversized file");
    std::string bytes((size_t)n,0);
    file.seekg(0);
    if (!file.read(bytes.data(),n)) throw std::runtime_error("read failed");
    if (bytes.compare(0,2,"\xff\xfe")==0) {
        if (bytes.size()%2) throw std::runtime_error("invalid utf16");
        wstring s(bytes.size()/2-1,0);
        memcpy(s.data(),bytes.data()+2,s.size()*2);
        return s;
    }
    if (bytes.compare(0,3,"\xef\xbb\xbf")==0) bytes.erase(0,3);
    return winrt::to_hstring(bytes).c_str();
}
static JsonObject positionJson(const GroupPosition& position) {
    JsonObject pos;
    num(pos,L"cell",position.cell);
    num(pos,L"rows",position.rows);
    num(pos,L"gutters",position.gutters);
    num(pos,L"headers",position.headers);
    return pos;
}
static GroupPosition readPosition(const JsonObject& pos) {
    auto read=[&](PCWSTR key) {
        return static_cast<int>(std::clamp(pos.GetNamedNumber(key),0.,1000000.));
    };
    return {read(L"cell"),read(L"rows"),read(L"gutters"),read(L"headers")};
}
static JsonObject tileJson(const Tile& t) {
    JsonObject o;
    put(o,L"id",t.app.id); put(o,L"name",t.app.name); put(o,L"link",t.app.link);
    put(o,L"title",t.title); put(o,L"image",t.image);
    if (t.imageIndex) num(o,L"imageIndex",t.imageIndex);
    num(o,L"labels",t.labels); num(o,L"color",t.color); num(o,L"opacity",t.opacity); num(o,L"trim",t.trim);
    if (t.replacePlate!=UseGlobal) num(o,L"replacePlate",t.replacePlate);
    if (t.notifications!=UseGlobal) num(o,L"notifications",t.notifications);
    if (t.playing!=UseGlobal) num(o,L"playing",t.playing);
    if (t.full) o.SetNamedValue(L"full",JsonValue::CreateBooleanValue(true));
    if (t.opens!=largestWidget) num(o,L"opens",t.opens);
    num(o,L"scale",t.scale); num(o,L"x",t.x); num(o,L"y",t.y);
    if (t.width!=1) num(o,L"width",t.width);
    if (t.height!=1) num(o,L"height",t.height);
    if (t.newRow) o.SetNamedValue(L"newRow",JsonValue::CreateBooleanValue(true));
    if (t.skip>0) num(o,L"skip",t.skip);
    if (t.folder()) {
        num(o,L"folderColor",t.folderColor); num(o,L"folderOpacity",t.folderOpacity);
        JsonArray children;
        for (const auto& child : t.children) children.Append(tileJson(child));
        o.SetNamedValue(L"children",children);
        if (!t.sections.empty()) {
            JsonArray sections;
            for (const auto& section : t.sections) {
                JsonObject s;
                put(s,L"name",section.name);
                num(s,L"count",section.count);
                if (section.position.cell>=0) s.SetNamedValue(L"position",positionJson(section.position));
                sections.Append(s);
            }
            o.SetNamedValue(L"sections",sections);
        }
    }
    return o;
}
static Tile readTile(const JsonObject& o) {
    Tile t;
    t.app={str(o,L"id"),str(o,L"name"),str(o,L"link")};
    if (t.app.id.empty()) throw std::runtime_error("invalid tile");
    t.title=str(o,L"title"); t.image=str(o,L"image");
    auto number=[&](auto key,int lo,int hi) {return (int)std::clamp(o.GetNamedNumber(key),(double)lo,(double)hi);};
    t.labels=o.HasKey(L"labels")?number(L"labels",-1,2):Always;
    if (t.labels==0) t.labels=UseGlobal;
    t.opacity=o.HasKey(L"opacity")?number(L"opacity",-1,100):100;
    t.trim=o.HasKey(L"trim")?number(L"trim",-1,1):UseGlobal;
    t.replacePlate=o.HasKey(L"replacePlate")?number(L"replacePlate",-1,1):UseGlobal;
    if (o.HasKey(L"notifications")) t.notifications=number(L"notifications",UseGlobal,ReadNotifications);
    if (o.HasKey(L"playing")) t.playing=number(L"playing",-1,1);
    t.full=o.GetNamedBoolean(L"full",false);
    if (o.HasKey(L"opens")) t.opens=number(L"opens",0,largestWidget);
    if (o.HasKey(L"imageIndex")) t.imageIndex=number(L"imageIndex",-65535,65535);
    t.color=number(L"color",0,0xffffff);
    t.newRow=o.GetNamedBoolean(L"newRow",false);
    if (o.HasKey(L"skip")) t.skip=number(L"skip",0,10000);
    if (o.HasKey(L"folderColor")) t.folderColor=number(L"folderColor",0,0xffffff);
    if (o.HasKey(L"folderOpacity")) t.folderOpacity=number(L"folderOpacity",-1,100);
    t.scale=number(L"scale",0,300); t.x=number(L"x",-100,100); t.y=number(L"y",-100,100);
    if (o.HasKey(L"width")) t.width=number(L"width",1,largestSpan);
    if (o.HasKey(L"height")) t.height=number(L"height",1,largestSpan);
    return t;
}
// Inconsistent sections are ignored. The tiles of the folder are kept.
static void readSections(const JsonObject& o,Tile& folder) {
    if (!o.HasKey(L"sections")) return;
    Ids names;
    size_t total=0;
    for (auto v : o.GetNamedArray(L"sections")) {
        const auto s=v.GetObject();
        Section section{str(s,L"name"),static_cast<int>(std::clamp(s.GetNamedNumber(L"count"),0.,100000.))};
        if (s.HasKey(L"position")) section.position=readPosition(s.GetNamedObject(L"position"));
        total+=static_cast<size_t>(section.count);
        if (!names.insert(section.name).second) total=folder.children.size()+1;
        folder.sections.push_back(std::move(section));
    }
    if (total!=folder.children.size()) folder.sections.clear();
    folder.tidy();
}
// Windows does not replace a file while another program reads it, as an antivirus or a backup
// does. That only lasts for a moment.
static bool replaceFile(const fs::path& draft,const fs::path& file) {
    for (int tries=0;tries<10;++tries) {
        if (tries) Sleep(50);
        if (MoveFileExW(draft.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        const auto error=GetLastError();
        if (error!=ERROR_ACCESS_DENIED && error!=ERROR_SHARING_VIOLATION) return false;
    }
    return false;
}
void Layout::save(const fs::path& path) const {
    JsonObject root;
    // Releases without folders reject version 2 and leave the file intact.
    const bool folders=std::any_of(groups.begin(),groups.end(),[](const Group& g) {
        return std::any_of(g.tiles.begin(),g.tiles.end(),[](const Tile& t){return t.folder();});
    });
    num(root,L"version",folders?2:1);
    JsonObject options;
    num(options,L"columns",style.columns); num(options,L"labels",style.labels);
    num(options,L"zoom",style.zoom); num(options,L"tint",style.tint);
    num(options,L"tileColor",style.tileColor); num(options,L"shade",style.shade);
    num(options,L"folderColor",style.folderColor); num(options,L"folderOpacity",style.folderOpacity);
    num(options,L"opacity",style.opacity); put(options,L"image",style.image);
    num(options,L"blur",style.blur);
    num(options,L"animation",static_cast<int>(style.animation));
    options.SetNamedValue(L"updates",JsonValue::CreateBooleanValue(style.updates));
    num(options,L"notifications",style.notifications);
    options.SetNamedValue(L"playing",JsonValue::CreateBooleanValue(style.playing));
    options.SetNamedValue(L"fullScreen",JsonValue::CreateBooleanValue(style.fullScreen));
    num(options,L"across",static_cast<int>(style.across));
    num(options,L"down",static_cast<int>(style.down));
    if (!style.language.empty()) put(options,L"language",style.language);
    options.SetNamedValue(L"wallpaper",JsonValue::CreateBooleanValue(style.wallpaper));
    options.SetNamedValue(L"trim",JsonValue::CreateBooleanValue(style.trim));
    options.SetNamedValue(L"replacePlate",JsonValue::CreateBooleanValue(style.replacePlate));
    options.SetNamedValue(L"scrollVertical",JsonValue::CreateBooleanValue(style.scrollVertical));
    options.SetNamedValue(L"scrollHorizontal",JsonValue::CreateBooleanValue(style.scrollHorizontal));
    root.SetNamedValue(L"style",options);
    root.SetNamedValue(L"initialized",JsonValue::CreateBooleanValue(initialized));
    if (menuWidth>0) num(root,L"menuWidth",menuWidth);
    if (menuHeight>0) num(root,L"menuHeight",menuHeight);
    JsonArray seen, all;
    for (auto& id : previous) seen.Append(JsonValue::CreateStringValue(id));
    root.SetNamedValue(L"previous",seen);
    for (auto& g : groups) {
        JsonObject group;
        put(group,L"name",g.name);
        group.SetNamedValue(L"columnBreak",JsonValue::CreateBooleanValue(g.columnBreak));
        if (g.column>=0) num(group,L"column",g.column);
        if (g.gap>0) num(group,L"gap",g.gap);
        if (g.position.cell>=0) group.SetNamedValue(L"position",positionJson(g.position));
        JsonArray tiles;
        for (const auto& t : g.tiles) tiles.Append(tileJson(t));
        group.SetNamedValue(L"tiles",tiles);
        all.Append(group);
    }
    root.SetNamedValue(L"groups",all);
    auto tmp=path;
    tmp+=L".tmp";
    auto bytes=winrt::to_string(root.Stringify());
    std::ofstream file(tmp,std::ios::binary);
    file.write(bytes.data(),bytes.size());
    file.close();
    if (!file || !replaceFile(tmp,path))
        throw std::runtime_error("save failed");
}
Layout Layout::load(const fs::path& path) {
    Layout layout;
    if (!fs::exists(path)) return layout;
    auto root=JsonObject::Parse(readText(path));
    const auto version=root.GetNamedNumber(L"version");
    if (version!=1 && version!=2) throw std::runtime_error("version");
    if (root.HasKey(L"style")) {
        auto o=root.GetNamedObject(L"style");
        auto& a=layout.style;
        auto n=[&](auto key,int lo,int hi) {return (int)std::clamp(o.GetNamedNumber(key),(double)lo,(double)hi);};
        a.columns=n(L"columns",3,5); a.zoom=n(L"zoom",20,300);
        a.labels=n(L"labels",0,2)==Always?Always:Never;
        a.tint=n(L"tint",0,0xffffff); a.tileColor=n(L"tileColor",0,0xffffff);
        a.shade=n(L"shade",0,100); a.opacity=n(L"opacity",0,100);
        if (o.HasKey(L"folderColor")) a.folderColor=n(L"folderColor",0,0xffffff);
        if (o.HasKey(L"folderOpacity")) a.folderOpacity=n(L"folderOpacity",-1,100);
        a.wallpaper=o.GetNamedBoolean(L"wallpaper"); a.image=str(o,L"image");
        if (o.HasKey(L"blur")) a.blur=n(L"blur",0,100);
        if (o.HasKey(L"animation")) a.animation=static_cast<Animation>(n(L"animation",0,2));
        a.trim=o.HasKey(L"trim") && o.GetNamedBoolean(L"trim");
        a.replacePlate=o.HasKey(L"replacePlate") && o.GetNamedBoolean(L"replacePlate");
        a.scrollVertical=!o.HasKey(L"scrollVertical") || o.GetNamedBoolean(L"scrollVertical");
        a.scrollHorizontal=!o.HasKey(L"scrollHorizontal") || o.GetNamedBoolean(L"scrollHorizontal");
        if (o.HasKey(L"language")) a.language=str(o,L"language");
        a.updates=o.HasKey(L"updates") && o.GetNamedBoolean(L"updates");
        if (o.HasKey(L"notifications")) a.notifications=n(L"notifications",NoNotifications,ReadNotifications);
        a.playing=o.HasKey(L"playing") && o.GetNamedBoolean(L"playing");
        a.fullScreen=!o.HasKey(L"fullScreen") || o.GetNamedBoolean(L"fullScreen");
        if (o.HasKey(L"across")) a.across=static_cast<Across>(n(L"across",0,3));
        if (o.HasKey(L"down")) a.down=static_cast<Down>(n(L"down",0,2));
    }
    layout.initialized=root.GetNamedBoolean(L"initialized");
    const auto length=[&root](PCWSTR key) {return root.HasKey(key)?static_cast<int>(std::clamp(root.GetNamedNumber(key),static_cast<double>(leastMenu),32767.)):0;};
    layout.menuWidth=length(L"menuWidth");
    layout.menuHeight=length(L"menuHeight");
    for (auto s : root.GetNamedArray(L"previous")) layout.previous.insert(s.GetString().c_str());
    for (auto it : root.GetNamedArray(L"groups")) {
        auto g=it.GetObject();
        auto name=str(g,L"name");
        if (name.empty() || layout.index(name)>=0) throw std::runtime_error("invalid group");
        const auto column=std::clamp(g.GetNamedNumber(L"column",-1),-1.,255.);
        const auto gap=std::clamp(g.GetNamedNumber(L"gap",0),0.,4096.);
        layout.groups.push_back({name,{},g.GetNamedBoolean(L"columnBreak",false),
                                 static_cast<int>(column),static_cast<int>(gap)});
        if (g.HasKey(L"position")) layout.groups.back().position=readPosition(g.GetNamedObject(L"position"));
        for (auto v : g.GetNamedArray(L"tiles")) {
            auto o=v.GetObject();
            Tile t=readTile(o);
            Ids unique{t.app.id};
            if (o.HasKey(L"children")) for (auto c : o.GetNamedArray(L"children")) {
                t.children.push_back(readTile(c.GetObject()));
                if (!unique.insert(t.children.back().app.id).second) throw std::runtime_error("invalid tile");
            }
            readSections(o,t);
            if (std::any_of(unique.begin(),unique.end(),[&](const wstring& id){return layout.find(id)!=nullptr;}))
                throw std::runtime_error("invalid tile");
            if (t.children.size()==1) {
                Tile only=std::move(t.children.front());
                only.newRow=false;
                only.skip=t.skip;
                t=std::move(only);
            }
            layout.groups.back().tiles.push_back(std::move(t));
        }
    }
    // Earlier versions allowed empty groups. Transfer their column breaks on load.
    for (size_t i=layout.groups.size();i>0;--i) layout.eraseEmptyGroup(i-1);
    return layout;
}

}
