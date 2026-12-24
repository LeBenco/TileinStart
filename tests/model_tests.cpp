#include "../src/language.h"
#include <roapi.h>
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>

using namespace tis;
std::string fileBytes(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file),{}};
}
// Every text of the program must be in fr.po, and fr.po holds nothing else.
void checkTranslations() {
    using namespace language;
    const auto odd=parse("\xEF\xBB\xBFmsgid \"\"\r\nmsgstr \"Language: x\\n\"\r\n\r\nmsgid \"a\"\r\n\"b\\t\\\"c\"\r\nmsgstr \"\"\r\n\"d\"\r\n\"\\\\e\"\r\n"
        "#, fuzzy\nmsgid \"doubtful\"\nmsgstr \"x\"\n#~ msgid \"old\"\n#~ msgstr \"x\"\n"
        "msgctxt \"menu\"\nmsgid \"context\"\nmsgstr \"x\"\nmsgid \"one\"\nmsgid_plural \"many\"\nmsgstr[0] \"x\"\nmsgstr[1] \"y\"\n"
        "msgid \"empty\"\nmsgstr \"\"\nmsgid \"last\"\nmsgstr \"z\"");
    assert(odd==(Catalog{{L"ab\t\"c",L"d\\e"},{L"last",L"z"}}));
    assert(parse("msgid \"a\"\nmsgstr \"\xE9\"\n").empty()); // Not UTF-8.
    const auto french=parse(fileBytes("lang/fr.po"));
    std::set<wstring> used;
    const auto collect=[&](const fs::path& path,const std::regex& pattern) {
        const auto text=fileBytes(path);
        for (std::sregex_iterator it(text.begin(),text.end(),pattern),end;it!=end;++it)
            for (const auto& entry:parse("msgid \""+(*it)[1].str()+"\"\nmsgstr \"x\"\n")) used.insert(entry.first);
    };
    for (const auto& entry:fs::directory_iterator("src")) {
        const auto type=entry.path().extension();
        if (type==L".cpp" || type==L".h")
            collect(entry.path(),std::regex("\\b(?:tr|N_)\\(L\"((?:[^\"\\\\]|\\\\.)*)\""));
        else if (type==L".rc")
            collect(entry.path(),std::regex("(?:CAPTION|TEXT|PUSHBUTTON|CONTROL) \"([^\"]+)\""));
    }
    std::set<wstring> known;
    for (const auto& entry:french) known.insert(entry.first);
    const auto report=[](const char* problem,const std::set<wstring>& texts,const std::set<wstring>& reference) {
        for (const auto& text:texts) if (!reference.count(text)) std::cerr << problem << fs::path(text).u8string() << '\n';
    };
    report("Missing from fr.po: ",used,known);
    report("Unused in fr.po: ",known,used);
    assert(known==used);

    const auto folder=fs::temp_directory_path()/(L"tis-lang-"+std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(folder);
    std::ofstream(folder/L"fr.po") << "msgid \"Cancel\"\nmsgstr \"Abandonner\"\n";
    std::ofstream(folder/L"pt_BR.po") << "msgid \"Cancel\"\nmsgstr \"Cancelar\"\n";
    std::ofstream(folder/L"notes.txt") << "msgid \"Cancel\"\nmsgstr \"No\"\n";
    load({L"lang",folder,folder/L"absent"});
    fs::remove_all(folder);
    const auto list=choices();
    assert(list.size()==3 && list[0].tag==L"en" && list[0].name==L"English" && list[1].tag==L"fr" &&
           list[1].name==L"Français" && list[2].tag==L"pt-BR");
    select(L"fr");
    // Later files win text by text.
    assert(wstring(tr(L"Cancel"))==L"Abandonner" && wstring(tr(L"Save"))==L"Enregistrer");
    assert(tr(L"Windows could not perform this action. Code {0}.",L"5")==L"Windows n’a pas pu exécuter cette action. Code 5.");
    assert(groupTitle(L"New")==L"Nouveautés" && groupTitle(L"New group 12")==L"Nouveau groupe 12" &&
           groupTitle(L"New group photo")==L"New group photo" && groupTitle(L"Cancel")==L"Cancel");
    select(L"pt-PT");
    assert(wstring(tr(L"Cancel"))==L"Cancelar" && wstring(tr(L"Save"))==L"Save");
    // The texts of the program are in English: English needs no file.
    select(L"en-GB");
    assert(wstring(tr(L"Cancel"))==L"Cancel");
    // A language that is no longer installed follows Windows.
    select({});
    const wstring system=tr(L"Save");
    select(L"ja");
    assert(tr(L"Save")==system);
    select(L"en");
    std::cout << "PASS translations, PO syntax, language choice and group names\n";
}
int main() {
    checkTranslations();
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 2;
    vector<App> catalog{{L"Test!App",L"Editor",{}},{L"Music",L"Editor",{}},
        {L"Word",L"Word processor",expanded(L"%TEMP%\\Test.lnk")}};
    vector<App> list{catalog[1],catalog[0],catalog[2]};
    Layout l;
    assert(l.sync(list) && !l.sync(list));
    assert(l.groups.size()==1 && l.groups[0].tiles[1].app.id==L"Test!App");
    assert(!l.add(0,catalog[0]));
    l.groups.push_back({L"Work",{}});
    l.move(0,1,1,0);
    auto& t=l.groups[1].tiles[0];
    l.style.columns=5; l.style.tint=0x235567; l.style.zoom=115; l.style.blur=35; l.style.animation=Animation::FadeAndSlide; t.opacity=40; t.labels=Always; t.x=-19; t.y=47; t.scale=175; t.color=0x123456; t.title=L"Spaces \"œ\""; t.image=L"D:\\photo.png"; t.imageIndex=-7; t.replacePlate=1; l.style.replacePlate=true; l.style.scrollVertical=false;
    auto copy=t;
    l.remove(0,L"music");
    assert(!l.sync(list) && !l.find(L"music"));
    auto path=fs::temp_directory_path()/(L"tis-test-"+std::to_wstring(GetCurrentProcessId())+L".json");
    assert(!fs::exists(path));
    {
        Layout old;
        old.sync(catalog);
        assert(old.style.labels==Never && old.groups[0].tiles[0].labels==UseGlobal);
        // Version 1 stored hover as 0. Keep the two explicit states at 1 and 2.
        old.style.labels=0;
        for (int i=0;i<3;++i) old.groups[0].tiles[i].labels=i;
        old.save(path);
        auto restored=Layout::load(path);
        assert(restored.style.labels==Never);
        assert(restored.groups[0].tiles[0].labels==UseGlobal);
        assert(restored.groups[0].tiles[1].labels==Always);
        assert(restored.groups[0].tiles[2].labels==Never);
        restored.style.labels=Always;
        restored.save(path);
        auto again=Layout::load(path);
        fs::remove(path);
        assert(again.style.labels==Always && again.groups[0].tiles[0].labels==UseGlobal);
        assert(again.groups[0].tiles[1].labels==Always && again.groups[0].tiles[2].labels==Never);
        std::cout << "PASS legacy label migration and explicit tile settings after reload\n";
    }
    l.save(path);
    l=Layout::load(path);
    fs::remove(path);
    assert(!l.sync(list) && !l.find(L"Music"));
    assert(l.sync({}) && l.groups.size()==2);
    list.push_back({L"New!App",L"Newcomer",{}});
    assert(l.sync(list) && l.groups[2].name==L"New" && l.groups[2].tiles.size()==2);
    auto& after=l.groups[1].tiles[0];
    assert(after.app.id==copy.app.id && after.labels==Always && after.opacity==40 && after.color==copy.color && after.title==copy.title);
    assert(after.x==copy.x && after.y==copy.y && after.scale==copy.scale && after.image==copy.image && after.imageIndex==-7);
    assert(after.replacePlate==1 && l.style.replacePlate);
    assert(!l.style.scrollVertical && l.style.scrollHorizontal && Layout{}.style.scrollVertical);
    assert(l.style.blur==35 && Layout{}.style.blur==0);
    assert(l.style.animation==Animation::FadeAndSlide && Layout{}.style.animation==Animation::Fade);
    assert(l.find(L"TEST!app")==&after);
    l.move(2,0,2,2);
    assert(l.groups[2].tiles[0].app.id==L"New!App");
    assert(l.previous.size()==4);
    assert(l.style.columns==5 && l.style.tint==0x235567 && l.style.zoom==115);
    // A user already added a custom tile while Windows export was unavailable.
    Layout partial;
    partial.groups.push_back({L"Work",{},false});
    const bool added=partial.add(0,catalog[0]);
    assert(added);
    partial.groups[0].tiles[0].title=L"My editor";
    Ids unknown;
    bool changed=partial.sync(list,&unknown);
    assert(changed);
    assert(partial.groups.size()==2 && partial.groups[0].tiles.size()==3);
    assert(partial.groups[1].tiles[0].title==L"My editor");
    partial.remove(0,L"Music");
    changed=partial.sync({catalog[0]},&unknown);
    assert(!changed);
    changed=partial.sync(list);
    assert(!changed && !partial.find(L"music"));
    Ids removed{L"MUSIC"};
    changed=partial.sync({catalog[0]},&removed);
    assert(changed && partial.previous.size()==3);
    changed=partial.sync(list,&unknown);
    assert(changed && partial.groups.size()==3);
    assert(partial.groups[2].name==L"New" && partial.groups[2].tiles.size()==1);
    assert(same(partial.groups[2].tiles[0].app.id,L"Music"));
    assert(partial.groups[1].tiles[0].title==L"My editor");
    Layout last;
    last.groups={{L"First",{}},{L"Column",{},true},{L"Next",{}},{L"Empty",{}}};
    for (size_t i=0;i<catalog.size();++i) last.add(i,catalog[i]);
    last.remove(1,catalog[1].id);
    assert(last.groups.size()==3 && last.groups[1].name==L"Next" && last.groups[1].columnBreak);
    last.remove(0,catalog[0].id);
    assert(!last.groups[0].columnBreak && last.groups[1].name==L"Empty");
    last.remove(0,catalog[2].id);
    assert(last.groups.size()==1 && last.groups[0].name==L"Empty");
    Layout single;
    single.sync({catalog.front()});
    single.remove(0,catalog.front().id);
    single.save(path);
    single=Layout::load(path);
    fs::remove(path);
    single.sync({catalog.front()});
    assert(single.groups.empty() && single.initialized);
    Layout emptyImport;
    emptyImport.sync({});
    assert(emptyImport.initialized && emptyImport.groups.empty());
    Layout existing;
    existing.groups={{L"First",{}},{L"Old empty",{},true},{L"Other empty",{}},{L"Next",{}},{L"Empty",{}}};
    existing.add(0,catalog[0]);
    existing.add(3,catalog[1]);
    existing.save(path);
    existing=Layout::load(path);
    fs::remove(path);
    assert(existing.groups.size()==2 && existing.groups[1].name==L"Next" && existing.groups[1].columnBreak);
    assert(existing.groups[0].tiles.at(0).app.id==catalog[0].id);
    assert(existing.groups[1].tiles.at(0).app.id==catalog[1].id);
    existing.sync({catalog[0],catalog[1]});
    assert(existing.groups.size()==2 && existing.index(L"Pinned")==-1);
    assert(existing.groups[0].column==-1 && existing.groups[0].gap==0);
    assert(existing.groups[0].position.cell==-1);
    const GroupPosition savedPosition{4,5,1,3};
    existing.groups[0].position=savedPosition;
    existing.groups[0].column=1;
    existing.groups[0].gap=2;
    existing.groups[1].column=3;
    existing.save(path);
    existing=Layout::load(path);
    fs::remove(path);
    assert(existing.groups[0].column==1 && existing.groups[0].gap==2);
    assert(existing.groups[1].column==3 && existing.groups[1].gap==0);
    assert(existing.groups[0].position==savedPosition && existing.groups[1].position.cell==-1);
    std::cout << "PASS last tile, empty imports, legacy empty groups, column inheritance and empty grid reload\n";
    Layout nested;
    nested.sync({catalog[0],catalog[1],catalog[2],{L"D",L"D",{}}});
    nested.groups.push_back({L"Other",{}});
    nested.move(0,3,1,0);
    nested.groups[0].tiles[1].scale=140;
    nested.merge(0,1,0,2); // An earlier tile onto a later one.
    assert(nested.groups[0].tiles.size()==2 && nested.groups[0].tiles[1].children.size()==2);
    const auto folderId=nested.groups[0].tiles[1].app.id;
    nested.merge(1,0,0,1); // The last tile of its group.
    assert(nested.groups.size()==1 && nested.groups[0].tiles[1].children.size()==3);
    assert(nested.holder(L"music")->app.id==folderId && nested.find(L"D")->app.name==L"D");
    nested.merge(0,1,0,0); // A folder never enters another tile.
    assert(nested.groups[0].tiles.size()==2);
    changed=nested.sync({catalog[0],catalog[1],catalog[2],{L"D",L"D",{}}});
    assert(!changed && nested.groups.size()==1);
    const bool duplicated=nested.add(0,catalog[1]);
    assert(!duplicated);
    auto& styled=nested.groups[0].tiles[1];
    styled.title=L"Tools"; styled.image=L"D:\\folder.png"; styled.labels=Always; styled.opacity=35; styled.scale=120;
    nested.style.language=L"en";
    nested.style.tint=0x102030; nested.style.shade=40;
    assert(folderFill(nested.style,styled).color==0x102030 && folderFill(nested.style,styled).opacity==40);
    nested.style.folderColor=0x405060; nested.style.folderOpacity=0;
    assert(folderFill(nested.style,styled).color==0x405060 && folderFill(nested.style,styled).opacity==0);
    styled.children[1].newRow=true;
    styled.folderColor=0x708090; styled.folderOpacity=85;
    nested.save(path);
    assert(readText(path).find(L"\"version\":2")!=wstring::npos);
    nested=Layout::load(path);
    const auto& stored=nested.groups[0].tiles[1];
    assert(stored.app.id==folderId && stored.children.size()==3 && stored.children[1].scale==140);
    assert(stored.title==L"Tools" && stored.image==L"D:\\folder.png" && stored.labels==Always);
    assert(nested.style.language==L"en" && Layout{}.style.language.empty());
    assert(stored.opacity==35 && stored.scale==120);
    assert(folderFill(nested.style).color==0x405060 && folderFill(nested.style).opacity==0);
    assert(folderFill(nested.style,stored).color==0x708090 && folderFill(nested.style,stored).opacity==85);
    assert(stored.children[0].app.id==L"Word" && stored.children[2].app.id==L"D");
    assert(!stored.children[0].newRow && stored.children[1].newRow && !stored.children[2].newRow);
    auto shorter=nested;
    const auto starter=shorter.take(0,1,1); // The next tile of the row now starts it.
    assert(!starter.newRow && shorter.groups[0].tiles[1].children[1].newRow);
    shorter.dissolve(0,1);
    for (const auto& tile:shorter.groups[0].tiles) assert(!tile.newRow);
    // Groups inside the folder survive storage, extraction and wrong data.
    auto grouped=nested;
    auto& sections=grouped.groups[0].tiles[1].sections;
    sections={{L"",1},{L"Games",2,{3,1,0,1}}};
    grouped.save(path);
    grouped=Layout::load(path);
    const auto& kept=grouped.groups[0].tiles[1];
    assert(kept.sections.size()==2 && kept.sections[1].name==L"Games" && kept.sections[1].count==2);
    assert(kept.sections[0].position.cell==-1 && kept.sections[1].position==(GroupPosition{3,1,0,1}));
    auto smaller=grouped;
    const auto alone=smaller.take(0,1,0); // Its unnamed group disappears.
    const auto& rest=smaller.groups[0].tiles[1];
    assert(same(alone.app.id,L"Word") && rest.sections.size()==1 && rest.sections[0].name==L"Games" && rest.sections[0].count==2);
    smaller.groups[0].tiles.push_back(alone);
    smaller.merge(0,2,0,1); // A new tile joins the last group.
    assert(smaller.groups[0].tiles[1].sections[0].count==3);
    grouped.groups[0].tiles[1].sections[1].count=7;
    grouped.save(path);
    grouped=Layout::load(path);
    assert(grouped.groups[0].tiles[1].sections.empty() && grouped.groups[0].tiles[1].children.size()==3);
    nested.remove(0,L"Word");
    const auto out=nested.take(0,1,0);
    assert(same(out.app.id,L"Music") && !nested.groups[0].tiles[1].folder() && nested.groups[0].tiles[1].app.id==L"D");
    nested.save(path);
    assert(readText(path).find(L"\"version\":1")!=wstring::npos);
    fs::remove(path);
    nested.merge(0,0,0,1);
    nested.dissolve(0,0);
    assert(nested.groups[0].tiles.size()==2 && nested.groups[0].tiles[0].app.id==L"D");
    std::cout << "PASS folder creation, additions, sync, versioned storage, extraction and collapse\n";
    {
        // Empty places in a group are stored with the tile that follows them.
        Layout holes;
        holes.groups={{L"G",{}},{L"H",{}}};
        for (const auto id:{L"a",L"b",L"c",L"d"}) holes.add(0,{id,id,{}});
        for (const auto id:{L"x",L"y"}) holes.add(1,{id,id,{}});
        auto& tiles=holes.groups[0].tiles;
        tiles[1].skip=2; // a _ _ b c d
        const auto file=fs::temp_directory_path()/(L"tis-holes-"+std::to_wstring(GetCurrentProcessId())+L".json");
        holes.save(file);
        const auto loaded=Layout::load(file);
        fs::remove(file);
        assert(loaded.groups[0].tiles[0].skip==0 && loaded.groups[0].tiles[1].skip==2 && loaded.groups[0].tiles[2].skip==0);
        // A removed tile gives up its own place. The empty ones before it stay.
        holes.remove(0,L"b");
        assert(tiles.size()==3 && tiles[1].app.id==L"c" && tiles[1].skip==2);
        // A tile inserted before another takes its place.
        holes.move(1,0,0,1);
        assert(tiles[1].app.id==L"x" && tiles[1].skip==2 && tiles[2].app.id==L"c" && tiles[2].skip==0);
        // A folder stands where its first tile stood, and a single tile left gets the place back.
        holes.merge(0,2,0,1);
        assert(tiles.size()==3 && tiles[1].folder() && tiles[1].skip==2 && tiles[1].children[0].skip==0 && tiles[2].skip==0);
        const auto taken=holes.take(0,1,1);
        assert(taken.app.id==L"c" && !tiles[1].folder() && tiles[1].app.id==L"x" && tiles[1].skip==2);
        holes.merge(0,2,0,1);
        holes.dissolve(0,1);
        assert(tiles.size()==3 && tiles[1].app.id==L"x" && tiles[1].skip==2 && tiles[2].app.id==L"d" && tiles[2].skip==0);
        // A tile that leaves for another group hands the empty places to the next one.
        holes.move(0,1,1,0);
        assert(tiles.size()==2 && tiles[1].app.id==L"d" && tiles[1].skip==2);
        assert(holes.groups[1].tiles[0].app.id==L"x" && holes.groups[1].tiles[0].skip==0);
        std::cout << "PASS empty places: storage, removal, insertion, folders and departure\n";
    }
    {
        // Windows 10 groups, in Windows cells: a medium tile is 2 by 2 and a row of this menu holds three.
        const auto tile=[](const wchar_t* id,int column,int row,int width=2,int height=2) {
            StartTile t;
            t.app={id,id,{}};
            t.column=column; t.row=row; t.width=width; t.height=height;
            return t;
        };
        const auto ids=[](const vector<Tile>& tiles) {wstring s; for (const auto& t:tiles) s+=t.app.id+L"+"+std::to_wstring(t.skip)+L" "; return s;};
        // The second row holds one tile: the two places after it stay empty.
        StartGroup music{L"Songs",{tile(L"m5",0,4),tile(L"m1",0,0),tile(L"m3",4,0),tile(L"m4",0,2),tile(L"m2",2,0),tile(L"m6",2,4)}};
        music.column=1;
        StartTile folder;
        folder.name=L"Desktop"; folder.column=2; folder.row=0;
        folder.tiles={tile(L"f4",0,2),tile(L"f1",0,0),tile(L"f2",2,0),tile(L"f3",4,0),tile(L"f5",2,2),tile(L"f6",0,4)};
        // Windows row 2 is empty: it takes no room here.
        StartGroup office{L"Office",{tile(L"o2",4,0),folder,tile(L"o1",0,0),tile(L"o3",4,4)}};
        // A wide tile: the order only.
        StartGroup mixed{L"Mixed",{tile(L"x2",4,0),tile(L"x1",0,0,4,2),tile(L"x3",0,2)}};
        // A folder whose tiles are all here already brings nothing. One left with a single tile is that tile.
        StartTile lone,gone;
        lone.name=L"Alone"; lone.tiles={tile(L"m1",0,0),tile(L"s1",2,0)};
        gone.column=2; gone.tiles={tile(L"m2",0,0),tile(L"m3",2,0)};
        StartGroup others{L"Rest",{gone,lone,tile(L"s2",4,0)}};
        StartGroup none{L"Empty",{tile(L"m1",0,0)}};
        // The fourth tile of a row: only a menu with four tiles in a row keeps the places.
        StartGroup wide{L"Large",{tile(L"w2",6,0),tile(L"w1",0,0)}};
        Layout w;
        assert(w.style.columns==3);
        w.adopt({music,office,mixed,others,none,wide});
        assert(w.groups.size()==5 && w.groups[0].name==L"Songs" && w.groups[0].column==1 && w.groups[4].name==L"Large");
        assert(ids(w.groups[0].tiles)==L"m1+0 m2+0 m3+0 m4+0 m5+2 m6+0 ");
        const auto& desk=w.groups[1].tiles;
        assert(desk.size()==4 && desk[0].app.id==L"o1" && desk[1].folder() && desk[2].app.id==L"o2" && desk[3].app.id==L"o3");
        assert(desk[0].skip==0 && desk[1].skip==0 && desk[2].skip==0 && desk[3].skip==2);
        assert(desk[1].title==L"Desktop" && desk[1].app.id.rfind(L"folder:",0)==0 && ids(desk[1].children)==L"f1+0 f2+0 f3+0 f4+0 f5+0 f6+0 ");
        // In the folder, the second Windows row stops after two tiles: the last tile starts a row.
        for (size_t i=0;i<6;++i) assert(desk[1].children[i].newRow==(i==5));
        assert(ids(w.groups[2].tiles)==L"x1+0 x2+0 x3+0 ");
        assert(ids(w.groups[3].tiles)==L"s1+0 s2+1 " && !w.groups[3].tiles[0].folder());
        assert(ids(w.groups[4].tiles)==L"w1+0 w2+0 ");
        for (auto id:{L"m6",L"f6",L"o3",L"x3",L"s1",L"w2"}) assert(w.previous.count(id) && w.find(id));
        Layout four;
        four.style.columns=4;
        four.adopt({wide});
        assert(ids(four.groups[0].tiles)==L"w1+0 w2+2 ");
        // Windows allows a group without a name and two groups with the same one. The layout does not:
        // each gets a name of its own, and the saved file reads back.
        Layout named;
        named.adopt({StartGroup{L"",{tile(L"n1",0,0)}},StartGroup{L"Games",{tile(L"n2",0,0)}},StartGroup{L"",{tile(L"n3",0,0)}},StartGroup{L"Games",{tile(L"n4",0,0)}}});
        assert(named.groups.size()==4 && named.groups[0].name==L"New group" && named.groups[1].name==L"Games");
        assert(named.groups[2].name==L"New group 2" && named.groups[3].name==L"Games 2");
        const auto names=fs::temp_directory_path()/(L"tis-test-names-"+std::to_wstring(GetCurrentProcessId())+L".json");
        named.save(names);
        const auto again=Layout::load(names);
        fs::remove(names);
        assert(again.groups.size()==4 && again.groups[3].name==L"Games 2" && again.groups[3].tiles[0].app.id==L"n4");
        std::cout << "PASS Windows 10 import: folders, order, places, sizes that keep the order only, group names\n";
    }
    RoUninitialize();
    std::cout << "PASS import, identities, removal, persistence, re-pin, groups, appearance, partial Shell sync\n";
}
