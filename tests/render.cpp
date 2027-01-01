// Render using the same view as the executable without installing a hook or displaying any windows.
#include "../src/main.cpp"
#include "../src/app_paths.h"
#include "../src/start_actions.h"
#include <functional>
#include <winrt/base.h>
#include <iostream>
#include <cassert>
#include <cstdlib>

static void checkPowerOptions() {
    using namespace tis::sidebar;
    using List=std::vector<Command>;
    assert(commands({false,false,false,false,true}).empty());
    assert((commands({false,true,true,true,false})==
            List{Command::hibernate,Command::off,Command::restart}));
    assert((commands({true,true,true,true,true})==
            List{Command::sleep,Command::hibernate,Command::updateOff,Command::updateRestart}));
    assert((commands({false,false,false,true,true})==List{Command::updateRestart}));
    assert((commands({false,false,true,false,false})==List{Command::off}));
    assert(shutdownFlags(Command::cancel)==0 && shutdownFlags(Command::sleep)==0);
    assert(shutdownFlags(Command::hibernate)==0);
    assert(execute(Command::identity)==ERROR_INVALID_PARAMETER);
    for (auto action:{Command::identity,Command::manage,Command::lock,Command::switchUser,Command::signOut})
        assert(shutdownFlags(action)==0);
    assert(shutdownFlags(Command::off)==SHUTDOWN_POWEROFF);
    assert(shutdownFlags(Command::restart)==SHUTDOWN_RESTART);
    assert(shutdownFlags(Command::updateOff)==(SHUTDOWN_POWEROFF|SHUTDOWN_INSTALL_UPDATES));
    assert(shutdownFlags(Command::updateRestart)==(SHUTDOWN_RESTART|SHUTDOWN_INSTALL_UPDATES));
    SYSTEM_POWER_CAPABILITIES caps{};
    caps.HiberFilePresent=TRUE;
    caps.SystemS4=TRUE;
    caps.HiberFileType=HIBERFILE_TYPE_REDUCED;
    assert(!canHibernate(caps));
    caps.HiberFileType=HIBERFILE_TYPE_FULL;
    assert(canHibernate(caps));
    caps.HiberFilePresent=FALSE;
    assert(!canHibernate(caps));
    std::cout << "PASS power menu filters, hibernation and non-forced update flags\n";
}

static void checkSearch() {
    using namespace tis;
    // Two names as a French Windows gives them: the search ignores accents and the order of words.
    const vector<App> list{
        {L"vscode",L"Visual Studio Code",{}}, {L"studio",L"Studio",{}},
        {L"param",L"Paramètres",{}}, {L"Microsoft.WindowsNotepad_8!App",L"Bloc-notes",{}},
        {L"win32",L"Studio Live",L"C:\\Menu\\Studio.lnk"}, {L"another",L"Studio",{}}
    };
    auto hitsByName=programs::match(list,L"  STUDIO ");
    assert(hitsByName.size()==4 && hitsByName[0].name==L"Studio" && hitsByName[1].name==L"Studio");
    assert(hitsByName[0].id!=hitsByName[1].id && hitsByName[2].id==L"win32" && hitsByName[3].id==L"vscode");
    assert(programs::match(list,L"PARAMETRES").at(0).id==L"param");
    assert(programs::match(list,L"notes bloc").at(0).name==L"Bloc-notes");
    assert(programs::match(list,L"notepad").at(0).name==L"Bloc-notes");
    assert(programs::match(list,L"code vis").at(0).id==L"vscode");
    assert(programs::match(list,L"absent").empty() && programs::match(list,L"   ").empty());
    const vector<App> shortcut{{L"file:C:\\ProgramData\\Windows\\Programs\\Tool.lnk",L"Tool",{}}};
    assert(programs::match(shortcut,L"windows").empty() && programs::match(list,L"8!app").empty());
    programs::Search search({900,280});
    search.filter({list.front()},L"studio",false);
    search.filter(list,L"studio",true);
    assert(search.rows[search.selected].name==L"Studio");
    search.select(9);
    assert(search.selected==3 && search.end()==4 && search.first>0);
    const auto row=search.row(search.selected);
    assert(search.at({row.X+10,row.Y+10})==3);
    const auto updated=vector<App>(list.rbegin(),list.rend());
    search.filter(updated,L"studio",true);
    assert(search.rows[search.selected].id==L"vscode");
    search.filter(updated,L"zzz",false);
    assert(search.rows.empty() && search.first==0 && search.selected==0);
    // An executable registered for the user without a shortcut must remain a
    // pinnable application even when the complete name is also a command.
    const wstring exe=L"C:\\Users\\Test\\AppData\\Local\\FileSpacer\\FileSpacer.exe";
    const App registered{L"file:"+exe,L"FileSpacer",exe};
    vector<App> candidates,all;
    mergeRegisteredPrograms(candidates,all,{},{registered});
    assert(all.size()==1 && candidates.size()==1 && candidates.front().link==exe);
    for (const auto* query:{L"file",L"filespacer",L"file spacer"}) {
        search.filter(all,query,false);
        assert(search.count()==1 && search.rows.front().id==registered.id);
    }
    search.filter({registered},L"filespacer",false,{{L"command:filespacer",L"filespacer",exe}});
    assert(search.count()==1 && !isCommand(search.rows.front()));
    search.filter({registered},L"filespacer /new",false,{{L"command:filespacer /new",L"filespacer /new",exe}});
    assert(search.count()==1 && isCommand(search.rows.front()));
    const App link{L"FileSpacer.FileSpacer",L"Files",L"C:\\Menu\\FileSpacer.lnk"};
    all={link};
    candidates.clear();
    mergeRegisteredPrograms(candidates,all,{{exe,link}},{registered});
    assert(all.size()==1 && candidates.size()==1 && candidates.front().id==link.id);
    mergeRegisteredPrograms(candidates,all,{{exe,link}},{registered});
    assert(all.size()==1 && candidates.size()==1);
    std::cout << "PASS application search, accents, word order, ID, ranking, paging and refresh\n";
}

static void checkProgramTree() {
    using namespace tis;
    ProgramCatalog data;
    // A name with an accent and one without go under the same letter.
    data.apps={{L"store",L"Éditeur",{}},{L"desk",L"3D",{}},{L"win32",L"Mix 10",{}},
               {L"user",L"Mix 2",{}},{L"other",L"Editeur",{}}};
    data.folders[L"WIN32"]={L"Tools",L"Audio"};
    data.folders[L"user"]={L"tools",L"Audio"};
    programs::Tree t({900,272});
    t.load(data);
    assert(t.sections.size()==3 && t.rows[0].title==L"0–9" && t.rows[2].title==L"E");
    assert(t.count()==7 && t.rows[6].folder() && t.rows[6].title==L"Tools");
    t.toggle(2);
    const auto cell=t.letter(2);
    assert(t.index && t.at({cell.X+10,cell.Y+10})==5);
    t.toggle(5);
    assert(!t.index && t.selected==6 && t.first>0);
    t.toggle(6);
    assert(t.rows[7].folder() && t.rows[7].title==L"Audio" && t.end()>7);
    t.toggle(7);
    assert(t.count()==10 && t.rows[8].app.id==L"user" && t.rows[9].app.id==L"win32");
    t.select(9);
    const auto r=t.row(t.selected);
    assert(t.at({r.X+20,r.Y+20})==9 && t.rows[9].depth==2);
    data.apps.push_back({L"new",L"Other",{}});
    t.load(data);
    assert(t.selected==11 && t.rows[t.selected].app.id==L"win32");
    t.parent();
    assert(t.rows[t.selected].title==L"Audio");
    t.parent();
    assert(t.count()==10 && t.expanded.size()==1);
    t.parent();
    t.toggle(t.selected);
    assert(t.count()==9 && t.expanded.empty());
    t.load({});
    assert(!t.count() && t.selected<0 && !t.first);
    std::cout << "PASS application tree, alphabet, merged folders, nested navigation, sorting and refresh\n";
}

static void checkSearchMenu() {
    using namespace tis::start_actions;
    using std::wstring;
    Labels labels;
    assert(wstring(labels.caption(false))==L"Pin to Start");
    assert(wstring(labels.caption(true))==L"Unpin from Start");
    auto verb=[](UINT n)->wstring {
        switch(n) {
            case 1:return L"PinToStartScreen";
            case 2:return L"unpinfromstartscreen";
            case 3:return L"taskbarpin";
            default:return {};
        }
    };
    for (bool hasTile:{false,true}) {
        HMENU menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,first,L"Open");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        // Captions as a German and a French Windows give them.
        AppendMenuW(menu,MF_STRING,first+1,L"An Start an&heften");
        AppendMenuW(menu,MF_STRING,first+2,L"Von Start lösen");
        AppendMenuW(menu,MF_STRING,first+4,L"É&pingler au menu Démarrer");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,first+3,L"Pin to taskbar");
        filter(menu,labels,verb);
        insert(menu,labels,hasTile?tis::MenuTarget::PinnedApp:tis::MenuTarget::UnpinnedApp);
        filter(menu,labels,verb); // A second pass when the popup opens.
        assert(GetMenuItemCount(menu)==(hasTile?6:5));
        assert(GetMenuItemID(menu,0)==toggle);
        assert(menuText(menu,0)==(hasTile?L"Von Start lösen":L"An Start an&heften"));
        if (hasTile) assert(GetMenuItemID(menu,1)==edit);
        assert(GetMenuItemID(menu,hasTile?3:2)==first);
        assert(GetMenuItemID(menu,hasTile?5:4)==first+3);
        DestroyMenu(menu);
    }
    std::cout << "PASS local Start actions, localized captions, edit and taskbar verb\n";
    for (bool shell:{false,true}) for (bool notified:{false,true}) {
        HMENU menu=CreatePopupMenu();
        if (shell) {
            AppendMenuW(menu,MF_STRING,first,L"Open");
            AppendMenuW(menu,MF_STRING,first+2,L"Unpin from Start");
            AppendMenuW(menu,MF_STRING,first+3,L"Pin to taskbar");
            filter(menu,labels,verb);
        }
        insert(menu,labels,tis::MenuTarget::Tile,nullptr,notified);
        filter(menu,labels,verb);
        const int own=notified?3:2;
        assert(GetMenuItemCount(menu)==(shell?own+3:own));
        assert(GetMenuItemID(menu,0)==edit && menuText(menu,0)==L"Customize\tF2");
        assert(GetMenuItemID(menu,1)==toggle && menuText(menu,1)==L"Remove tile\tDel");
        if (notified) assert(GetMenuItemID(menu,2)==tis::start_actions::clear && menuText(menu,2)==L"Clear notifications");
        if (shell) assert(GetMenuItemID(menu,own+1)==first && GetMenuItemID(menu,own+2)==first+3);
        DestroyMenu(menu);
    }
    // The caption of Windows in English, and in French with either apostrophe.
    for (const auto* caption:{L"Open file &location",L"Ouvrir l'emplacement du fichier",L"Ouvrir l’emplacement du fichier"}) {
        HMENU menu=CreatePopupMenu();
        insert(menu,labels,tis::MenuTarget::Tile,locationText);
        assert(!filter(menu,labels,verb) && GetMenuItemID(menu,2)==location);
        AppendMenuW(menu,MF_STRING,first+4,caption);
        assert(filter(menu,labels,verb) && GetMenuItemCount(menu)==3);
        assert(GetMenuItemID(menu,2)==first+4);
        DestroyMenu(menu);
    }
    assert(isLocation(L"OpenContaining",L"Dateipfad öffnen"));
    std::cout << "PASS grid menu and single file location command including delayed Shell items\n";
}

// A command typed in the search box. Nothing is started: only what would run is read.
// The blur of the background: a plain picture keeps its colour up to its edges, the border
// between two colours spreads the more the stronger the blur, and what is far from it stays.
static void checkBlur() {
    using namespace tis;
    using namespace Gdiplus;
    const auto at=[](const Picture& picture,double x,double y) {
        Color colour;
        picture->GetPixel(static_cast<int>(x*(picture->GetWidth()-1)),static_cast<int>(y*(picture->GetHeight()-1)),&colour);
        return colour;
    };
    auto plain=std::make_shared<Bitmap>(800,450,PixelFormat32bppPARGB);
    {
        Graphics g(plain.get());
        g.Clear(Color(255,40,120,200));
    }
    assert(blurred(plain,0)==plain && blurred(plain,-3)==plain && !blurred({},50));
    for (const int level:{1,7,30,100}) {
        const auto soft=blurred(plain,level);
        assert(soft && soft!=plain && soft->GetWidth()<=800 && soft->GetHeight()<=450);
        for (const double x:{0.,.5,1.}) for (const double y:{0.,.5,1.}) {
            const auto colour=at(soft,x,y);
            assert(colour.GetA()==255 && std::abs(colour.GetR()-40)<=1 && std::abs(colour.GetG()-120)<=1 && std::abs(colour.GetB()-200)<=1);
        }
    }
    auto halves=std::make_shared<Bitmap>(1600,900,PixelFormat32bppPARGB);
    {
        Graphics g(halves.get());
        g.Clear(Color(255,0,0,0));
        SolidBrush white(Color(255,255,255,255));
        g.FillRectangle(&white,800,0,800,900);
    }
    const auto weak=blurred(halves,20),strong=blurred(halves,100);
    for (const auto& soft:{weak,strong}) {
        assert(at(soft,.1,.5).GetR()<4 && at(soft,.9,.5).GetR()>251 && std::abs(at(soft,.5,.5).GetR()-128)<=24);
        int before=0;
        for (int i=0;i<=40;++i) {
            const int grey=at(soft,i/40.,.3).GetR();
            assert(grey>=before);
            before=grey;
        }
        // The same proportions as the picture.
        assert(std::abs(static_cast<int>(soft->GetWidth())*900-static_cast<int>(soft->GetHeight())*1600)<=1600);
    }
    // A little past the border: nearly white under a weak blur, clearly grey under a strong one.
    assert(at(weak,.53,.5).GetR()>at(strong,.53,.5).GetR()+30 && strong->GetWidth()<weak->GetWidth());
    // Each step of the slider counts, the first ones too: just past the border, the white
    // greys a little more at each level.
    int lighter=256;
    for (const int level:{2,5,7,10,13,20}) {
        const int grey=at(blurred(halves,level),.503,.5).GetR();
        assert(grey<lighter-3);
        lighter=grey;
    }
    // A picture smaller than what the blur works on is blurred all the same.
    auto speck=std::make_shared<Bitmap>(32,32,PixelFormat32bppPARGB);
    {
        Graphics g(speck.get());
        g.Clear(Color(255,200,30,30));
    }
    const auto tiny=blurred(speck,100);
    assert(tiny && tiny->GetWidth()>=1 && std::abs(at(tiny,.5,.5).GetR()-200)<=1);
    std::cout << "PASS background blur: plain colour kept to the edges, border spread by the level, far colours kept\n";
}
static void checkCommands() {
    using namespace tis;
    wchar_t windows[MAX_PATH]{},system[MAX_PATH]{};
    GetWindowsDirectoryW(windows,MAX_PATH);
    GetSystemDirectoryW(system,MAX_PATH);
    const auto ends=[](const wstring& text,const wchar_t* tail) {
        const size_t n=wcslen(tail);
        return text.size()>=n && _wcsicmp(text.c_str()+text.size()-n,tail)==0;
    };
    CommandLine line;
    // A console program of Windows, with or without its extension, spaces around it and arguments after it.
    auto found=findCommand(L"  cmd  ");
    assert(found.size()==1 && isCommand(found[0]) && opensTerminal(found[0]) && !isSetting(found[0]) && found[0].id==L"terminal:cmd" && found[0].name==L"cmd");
    assert(ends(found[0].link,L"\\cmd.exe") && commandLine(found[0],line) && ends(line.file,L"\\cmd.exe") && line.parameters.empty() && line.terminal);
    found=findCommand(L"cmd.exe /k dir \"C:\\Program Files\"");
    assert(found.size()==1 && commandLine(found[0],line) && ends(line.file,L"\\cmd.exe") && line.parameters==L"/k dir \"C:\\Program Files\"");
    // A program with a window.
    found=findCommand(L"notepad");
    assert(found.size()==1 && isCommand(found[0]) && !opensTerminal(found[0]) && found[0].id==L"command:notepad" && ends(found[0].link,L"\\notepad.exe"));
    assert(commandLine(found[0],line) && !line.terminal && ends(line.program,L"\\notepad.exe"));
    // A console file that is not a program needs its extension. It opens a window.
    found=findCommand(L"devmgmt.msc");
    assert(found.size()==1 && found[0].link.empty() && !opensTerminal(found[0]) && commandLine(found[0],line) && ends(line.file,L"\\devmgmt.msc"));
    assert(findCommand(L"devmgmt").empty());
    // A script opens a terminal. It is written here and never run.
    {
        wchar_t folder[MAX_PATH]{};
        GetTempPathW(MAX_PATH,folder);
        const auto script=wstring(folder)+L"tis-test-"+std::to_wstring(GetCurrentProcessId())+L".cmd";
        {std::ofstream out(script);out << "rem test\n";}
        found=findCommand(script+L" one two");
        assert(found.size()==1 && opensTerminal(found[0]) && found[0].link.empty() && commandLine(found[0],line) && same(line.file,script) && line.parameters==L"one two");
        DeleteFileW(script.c_str());
        assert(findCommand(script).empty());
    }
    // The address of a registered scheme, alone or with a page. An unknown scheme is nothing.
    for (const auto address:{L"ms-settings:",L"ms-settings:display",L"shell:startup"}) {
        found=findCommand(address);
        assert(found.size()==1 && found[0].id==wstring(L"command:")+address && found[0].link.empty() && !opensTerminal(found[0]));
        assert(commandLine(found[0],line) && line.file==address && line.parameters.empty());
    }
    assert(findCommand(L"zzqx-not-a-scheme:page").empty() && findCommand(L"shell:zzqx-not-a-folder").empty());
    // A folder or a file: as typed, quoted, or through a variable. Spaces need no quotes.
    for (const auto& path:{wstring(windows),L"\""+wstring(windows)+L"\"",wstring(L"%windir%")}) {
        found=findCommand(path);
        assert(found.size()==1 && !opensTerminal(found[0]) && commandLine(found[0],line) && same(line.file,windows) && line.parameters.empty());
    }
    found=findCommand(wstring(system)+L"\\cmd.exe /c exit");
    assert(found.size()==1 && commandLine(found[0],line) && same(line.file,wstring(system)+L"\\cmd.exe") && line.parameters==L"/c exit");
    assert(ends(found[0].link,L"\\cmd.exe"));
    // A path of the network is a command as typed, with its spaces: nothing is asked of a server
    // while the text is typed, so a server that does not exist costs no wait. Its programs are not read.
    {
        const auto before=GetTickCount64();
        for (const auto path:{L"\\\\zzqx-server",L"\\\\zzqx-server\\share",L"\\\\zzqx-server\\share\\a folder\\tool.exe"}) {
            found=findCommand(path);
            assert(found.size()==1 && found[0].id==wstring(L"command:")+path && found[0].link.empty() && !opensTerminal(found[0]));
            assert(commandLine(found[0],line) && line.file==path && line.parameters.empty() && line.program.empty());
        }
        found=findCommand(L"\"\\\\zzqx-server\\share\\tool.exe\" /quiet");
        assert(found.size()==1 && commandLine(found[0],line) && line.file==L"\\\\zzqx-server\\share\\tool.exe" && line.parameters==L"/quiet" && !line.terminal);
        found=findCommand(L"\\\\zzqx-server\\share\\run.cmd");
        assert(found.size()==1 && opensTerminal(found[0]));
        assert(GetTickCount64()-before<2000);
    }
    // Ordinary searches are not commands, nor are the paths of devices.
    for (const auto text:{L"",L"   ",L"zzqx-not-a-program",L"zzqx not a program",L"C:\\zzqx-not-a-folder",L"\\\\",L"\\\\?\\C:\\Windows",L"\\\\.\\pipe\\zzqx",L"\\\\zzqx*\\share",L"a",L"c:",L"note: buy some bread",L"what?"})
        assert(findCommand(text).empty());
    assert(!isCommand({L"setting:x",L"x",{}}) && !runCommand({L"zzqx",L"x",{}}));
    std::cout << "PASS typed commands: programs, terminals, arguments, schemes, paths here and on the network, ordinary text\n";
}
// An exported Windows 10 Start layout, as the Start layout schema describes it.
static void checkStartLayout() {
    using namespace tis;
    const vector<App> apps{{L"Contoso.Mail_x!App",L"Mail",{}},{L"Contoso.Word",L"Text",{}},{L"Contoso.Sheet",L"Spreadsheet",{}},{L"Contoso.Paint",L"Drawing",{}}};
    const wstring xml=LR"(<LayoutModificationTemplate xmlns:defaultlayout="http://schemas.microsoft.com/Start/2014/FullDefaultLayout" xmlns:start="http://schemas.microsoft.com/Start/2014/StartLayout" Version="1" xmlns="http://schemas.microsoft.com/Start/2014/LayoutModification">
  <LayoutOptions StartTileGroupCellWidth="6" />
  <DefaultLayoutOverride><StartLayoutCollection><defaultlayout:StartLayout GroupCellWidth="6">
    <start:Group Name="Desktop">
      <start:Folder Name="Office" Size="2x2" Column="2" Row="0">
        <start:DesktopApplicationTile Size="2x2" Column="2" Row="0" DesktopApplicationID="Contoso.Sheet" />
        <start:DesktopApplicationTile Size="2x2" Column="0" Row="0" DesktopApplicationID="Contoso.Word" />
        <start:Tile Size="2x2" Column="0" Row="2" AppUserModelID="Unknown!App" />
      </start:Folder>
      <start:Tile Size="4x2" Column="0" Row="2" AppUserModelID="Contoso.Mail_x!App" />
      <start:SecondaryTile Size="2x2" Column="4" Row="0" AppUserModelID="Edge" TileID="t" Arguments="a" DisplayName="Web" Square150x150LogoUri="x" />
    </start:Group>
    <start:Group Name="Empty">
      <start:Folder Name="Nothing" Size="2x2" Column="0" Row="0"><start:Tile Size="2x2" Column="0" Row="0" AppUserModelID="Unknown!App" /></start:Folder>
    </start:Group>
    <start:Group>
      <start:DesktopApplicationTile Size="1x1" Column="1" Row="3" DesktopApplicationID="Contoso.Paint" />
    </start:Group>
  </defaultlayout:StartLayout></StartLayoutCollection></DefaultLayoutOverride>
</LayoutModificationTemplate>)";
    const auto groups=parseStartLayout(xml,apps);
    // A group without a known tile is left out, as are unknown applications and web tiles.
    assert(groups.size()==2 && groups[0].name==L"Desktop" && groups[0].tiles.size()==2 && groups[1].name.empty());
    const auto& folder=groups[0].tiles[0];
    assert(folder.app.id.empty() && folder.name==L"Office" && folder.column==2 && folder.row==0 && folder.width==2 && folder.height==2);
    assert(folder.tiles.size()==2 && folder.tiles[0].app.id==L"Contoso.Sheet" && folder.tiles[0].column==2 && folder.tiles[1].app.id==L"Contoso.Word");
    const auto& mail=groups[0].tiles[1];
    assert(mail.app.id==L"Contoso.Mail_x!App" && mail.tiles.empty() && mail.width==4 && mail.height==2 && mail.column==0 && mail.row==2);
    const auto& paint=groups[1].tiles[0];
    assert(paint.app.id==L"Contoso.Paint" && paint.width==1 && paint.height==1 && paint.column==1 && paint.row==3);
    assert(parseStartLayout(L"<broken",apps).empty());
    Snapshot pinsRead;
    pinsRead.catalog=apps;
    const bool xmlRead=readStartPins(xml,pinsRead);
    assert(xmlRead && pinsRead.exported && pinsRead.startGroups.size()==2);
    assert(pinsRead.pinned.size()==4 && pinsRead.knownUnpinned.empty());
    assert(pinsRead.pinned[0].id==apps[2].id && pinsRead.pinned[1].id==apps[1].id);
    assert(pinsRead.pinned[2].id==apps[0].id && pinsRead.pinned[3].id==apps[3].id);
    // The model then orders the tiles of the folder as Windows shows them.
    Layout adopted;
    adopted.adopt(groups);
    assert(adopted.groups.size()==2 && adopted.groups[0].tiles.size()==2 && adopted.groups[0].tiles[0].folder());
    const auto& made=adopted.groups[0].tiles[0];
    assert(made.title==L"Office" && made.children.size()==2 && made.children[0].app.id==L"Contoso.Word" && made.children[1].app.id==L"Contoso.Sheet");
    std::cout << "PASS Windows 10 Start layout: groups, folders, sizes, unknown tiles\n";

    pinsRead.catalog[2].link=LR"(C:\Menu\Sheet.lnk)";
    const wstring json=LR"({"pinnedList":[
        {"desktopAppId":"contoso.WORD"},{"packagedAppId":"Contoso.Mail_x!App"},
        {"packagedAppId":"Unavailable!App"},{"secondaryTile":{}},
        {"desktopAppLink":"C:\\Menu\\Sheet.lnk"},{"desktopAppId":"Contoso.Sheet"}]})";
    const bool jsonRead=readStartPins(json,pinsRead);
    assert(jsonRead && pinsRead.startGroups.empty());
    assert(pinsRead.pinned.size()==3 && pinsRead.pinned[0].id==apps[1].id &&
           pinsRead.pinned[1].id==apps[0].id && pinsRead.pinned[2].id==apps[2].id);
    assert(pinsRead.knownUnpinned==Ids{apps[3].id});
    for (const auto* bad:{L"",L"<broken",L"{",L"{}",LR"({"pinnedList":[]})",
                         LR"({"pinnedList":[{"desktopAppId":"Contoso.Paint"},{"unknown":1}]})",
                         LR"({"pinnedList":[{"desktopAppId":"Contoso.Paint"},{"desktopAppLink":null}]})"}) {
        const bool accepted=readStartPins(bad,pinsRead);
        assert(!accepted);
        assert(pinsRead.pinned.size()==3 && pinsRead.pinned.front().id==apps[1].id &&
               pinsRead.knownUnpinned==Ids{apps[3].id});
    }
    Layout local;
    const bool imported=local.sync(pinsRead.pinned,&pinsRead.knownUnpinned);
    assert(imported);
    local.groups[0].tiles[0].title=L"Custom";
    local.remove(0,apps[0].id);
    const bool changed=local.sync(pinsRead.pinned,&pinsRead.knownUnpinned);
    const auto* removedTile=local.find(apps[0].id);
    assert(!changed && !removedTile);
    const bool removed=readStartPins(LR"({"pinnedList":[{"desktopAppId":"Contoso.Word"},{"desktopAppId":"Contoso.Sheet"}]})",pinsRead);
    const bool unpinned=local.sync(pinsRead.pinned,&pinsRead.knownUnpinned);
    assert(removed && unpinned);
    const bool restored=readStartPins(json,pinsRead);
    const bool repinned=local.sync(pinsRead.pinned,&pinsRead.knownUnpinned);
    assert(restored && repinned);
    assert(local.groups.size()==2 && local.groups[1].name==L"New" && local.groups[1].tiles.size()==1);
    assert(local.groups[1].tiles.front().app.id==apps[0].id && local.groups[0].tiles.front().title==L"Custom");
    std::cout << "PASS Windows 11 Start pins: order, identities, atomic fallback, local edits and repinning\n";
}
static void checkSettingsSearch() {
    using namespace tis;
    // A catalogue in the format of Windows. Texts given without a resource stay as written.
    const auto entry=[](PCWSTR file,PCWSTR application,PCWSTR identity,PCWSTR name,PCWSTR keywords=L"") {
        return wstring(L"<SearchableContent><Filename>")+file+L"</Filename><ApplicationInformation>"+application+
               L"</ApplicationInformation><SettingIdentity>"+identity+L"</SettingIdentity><SettingInformation><Description>"+name+
               L"</Description><HighKeywords>"+keywords+L"</HighKeywords></SettingInformation></SearchableContent>";
    };
    const wstring absent=L"HKEY_CURRENT_USER\\Software\\TileinStart\\Tests\\Absent";
    // A sample of the catalogue of a French Windows: names and keywords carry accents.
    const wstring xml=L"<?xml version=\"1.0\" encoding=\"utf-8\"?><PCSettings>"+
        entry(L"Apps",L"<FontFamily>Segoe MDL2 Assets</FontFamily><Glyph>G</Glyph>",L"<PageID>SettingsPageAppsSizes</PageID>",
              L"Applications et fonctionnalités",L"désinstaller des programmes;supprimer")+
        entry(L"Hide",L"",L"<PageID>SettingsPageTaskbar</PageID><SettingID>SystemSettings_Taskbar_Autohide</SettingID>",
              L"Masquer automatiquement la barre des tâches")+
        entry(L"Taskbar",L"",L"<PageID>SettingsPageTaskbar</PageID>",L"Paramètres de la barre des tâches")+
        entry(L"Fluent",L"<FontFamily>Segoe Fluent Icons</FontFamily><Glyph>F</Glyph>",L"<PageID>P5</PageID>",L"Police de Windows 11")+
        entry(L"Private",L"<FontFamily>Settings Fluent Icons</FontFamily><FontFilePath>x.ttf</FontFilePath><Glyph>P</Glyph>",L"<PageID>P6</PageID>",L"Police privée")+
        entry(L"Twice",L"",L"<PageID>SettingsPageTaskbar</PageID><SettingID>Other</SettingID>",L"Paramètres de la barre des tâches")+
        entry(L"Colours",L"<DeepLink>%windir%\\system32\\colorcpl.exe</DeepLink><Icon>%SystemRoot%\\System32\\colorui.dll,-1</Icon>",
              L"<PageID>{A}</PageID><HostID>{12B1697E-D3A0-4DBC-B568-CCF64A3F934D}</HostID>",L"Gestion des couleurs")+
        entry(L"Sound",L"<DeepLink>Microsoft.Sound\\2</DeepLink>",
              L"<PageID>{B}</PageID><HostID>{7E0522FC-1AC4-41CA-AFD0-3610417A9C41}</HostID>",L"Modifier les sons système")+
        entry(L"Security",L"<DeepLink>CoreIsolation</DeepLink>",
              L"<PageID>{C}</PageID><HostID>{6E6DDBCB-9C89-434B-A994-D5F22239523B}</HostID>",L"Isolation du noyau")+
        entry(L"Missing",L"",(L"<PageID>P1</PageID><Condition>shcond://v1#RegkeyExists;0;Regkey;"+absent+L"</Condition>").c_str(),L"Clef absente")+
        entry(L"NotMissing",L"",(L"<PageID>P2</PageID><Condition>shcond://v1#RegkeyExists;1;Regkey;"+absent+L"</Condition>").c_str(),L"Clef non présente")+
        entry(L"Ten",L"",L"<PageID>P3</PageID><Condition>shcond://v1#RegvalEquals;0;Regkey;HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion;Regval;CurrentMajorVersionNumber;RegvalExpected;10</Condition>",L"Version dix")+
        entry(L"Tablet",L"",L"<PageID>P4</PageID><Condition>shcond://v1#IsTabletPC;0</Condition>",L"Réglage de tablette")+
        L"</PCSettings>";
    const auto parsed=parseSettings(xml);
    const auto has=[&parsed](PCWSTR file) {
        return std::any_of(parsed.begin(),parsed.end(),[file](const Setting& item) {return item.app.id==wstring(L"setting:")+file;});
    };
    // Kept: what can be opened and applies here. A name repeated on one page gives one line.
    assert(parsed.size()==9 && has(L"Fluent") && has(L"Private") && has(L"Apps") && has(L"Hide") && has(L"Taskbar") && has(L"Colours") && has(L"Sound"));
    assert(has(L"NotMissing") && has(L"Ten"));
    assert(!has(L"Twice") && !has(L"Security") && !has(L"Missing") && !has(L"Tablet"));
    publishSettings(parsed);
    const auto first=[](PCWSTR query) {
        const auto found=findSettings(query);
        return found.empty()?wstring{}:found.front().name;
    };
    // By keyword, whatever the accents. Not inside a word, and not for a couple of letters.
    assert(first(L"desinstaller")==L"Applications et fonctionnalités" && first(L"DÉSINSTALLER des")==L"Applications et fonctionnalités");
    assert(findSettings(L"sinstaller").empty() && findSettings(L"de").empty() && findSettings(L"  ").empty());
    // The page before one of its controls.
    const auto bar=findSettings(L"barre des tâches");
    assert(bar.size()==2 && bar[0].name==L"Paramètres de la barre des tâches" && bar[1].name==L"Masquer automatiquement la barre des tâches");
    assert(isSetting(bar[0]) && !isSetting({L"Some.App!Id",L"Barre",{}}));
    // What opens each kind.
    const auto command=[](PCWSTR file,bool expectPage) {
        bool page=!expectPage;
        const auto text=settingCommand({wstring(L"setting:")+file,{},{}},page);
        assert(page==expectPage);
        return text;
    };
    assert(command(L"Apps",true)==L"page=SettingsPageAppsSizes");
    assert(command(L"Hide",true)==L"page=SettingsPageTaskbar&target=SystemSettings_Taskbar_Autohide");
    const auto ends=[](const wstring& text,const wstring& tail) {
        return text.size()>tail.size() && same(text.substr(text.size()-tail.size()),tail);
    };
    const auto colours=command(L"Colours",false),sound=command(L"Sound",false);
    assert(colours.find(L'%')==wstring::npos && ends(colours,L"\\system32\\colorcpl.exe"));
    assert(sound.find(L"control.exe\" /name Microsoft.Sound /page 2")!=wstring::npos && sound.find(L'%')==wstring::npos);
    bool page=false;
    assert(settingCommand({L"setting:Unknown",{},{}},page).empty());
    // A page shows its glyph, or the gear when it has none. A task shows its icon instead.
    wstring file;
    int index=0;
    wstring font;
    assert(settingGlyph({L"setting:Apps",{},{}},font)==L"G" && font==L"Segoe MDL2 Assets");
    assert(settingGlyph({L"setting:Fluent",{},{}},font)==L"F" && font==L"Segoe Fluent Icons");
    assert(settingGlyph({L"setting:Hide",{},{}},font)==L"\xE713" && font==L"Segoe MDL2 Assets");
    assert(settingGlyph({L"setting:Private",{},{}},font)==L"\xE713" && font==L"Segoe MDL2 Assets");
    assert(settingGlyph({L"setting:Colours",{},{}},font).empty() && settingIcon({L"setting:Colours",{},{}},file,index) && index==-1);
    assert(ends(file,L"\\colorui.dll") && !settingIcon({L"setting:Apps",{},{}},file,index));
    // In the search they follow the applications.
    programs::Search search({900,700});
    search.filter({{L"Some.App!Id",L"Barre latérale",{}}},L"barre",false,findSettings(L"barre"));
    assert(search.count()==3 && !isSetting(search.rows[0]) && isSetting(search.rows[1]) && isSetting(search.rows[2]));
    // The catalogue of this Windows, when it has one: every result can be shown and opened.
    loadSettings();
    for (const auto& found:findSettings(L"windows")) {
        bool real=false;
        assert(!found.name.empty() && isSetting(found) && !settingCommand(found,real).empty());
    }
    publishSettings({});
    std::cout << "PASS settings search: catalogue, conditions, keywords, ranking, commands, icons and the real list\n";
}

static void checkPersonalization() {
    using namespace tis;
    unsigned color=0;
    assert(parseColor(L"#0078D7",color) && color==0x0078d7);
    assert(parseColor(L"aBcDeF",color) && color==0xabcdef);
    for (const auto* invalid:{L"",L"#123",L"#1234567",L"12gg00",L"+abcde",L" 12345"})
        assert(!parseColor(invalid,color) && color==0xabcdef);
    for (unsigned w:{1u,16u,64u,256u}) for (unsigned h:{1u,16u,64u,256u}) {
        for (int zoom=20;zoom<=300;++zoom) {
            const auto fit=fitIcon(zoom,w,h);
            assert(fit.width>0 && fit.height>0 && fit.maxX>=0 && fit.maxY>=0);
            assert(std::abs(fit.width*h-fit.height*w)<0.001f);
            for (int sign:{-1,1}) {
                const float cx=.5f+static_cast<float>(sign*fit.maxX)*.005f;
                const float cy=.5f+static_cast<float>(sign*fit.maxY)*.005f;
                assert(cx-fit.width/2>=-.00001f && cx+fit.width/2<=1.00001f);
                assert(cy-fit.height/2>=-.00001f && cy+fit.height/2<=1.00001f);
            }
        }
    }
    assert(fitIcon(100,64,64).width==1.f && fitIcon(300,64,64).maxX==0);
    std::cout << "PASS hex colors and bounded zoom and offsets including legacy layouts\n";
}

static void checkSearchPin() {
    using namespace tis;
    Layout data;
    const App app{L"app.id",L"My program",L"C:\\Menu\\My program.lnk"};
    const App other{L"store_1!app",L"Other",{}};
    const bool empty=pinProgram(data,{});
    assert(!empty && data.groups.empty());
    const bool added=pinProgram(data,app);
    assert(added && !data.initialized && data.previous.empty());
    assert(data.index(L"New")==0 && data.groups.size()==1);
    auto& tile=data.groups[0].tiles[0];
    tile.title=L"My title";
    tile.scale=130;
    const bool imported=data.sync({other,app});
    assert(imported && data.groups.size()==2);
    assert(data.groups[1].tiles.size()==1 && data.groups[1].tiles[0].app.link==app.link);
    data.move(1,0,0,0);
    const bool duplicate=pinProgram(data,{L"APP.ID",L"Duplicate",{}});
    assert(!duplicate && data.groups.size()==1);
    assert(data.groups[0].tiles[0].title==L"My title" && data.groups[0].tiles[0].scale==130);
    data.remove(0,app.id);
    const bool restored=pinProgram(data,app);
    assert(restored && data.previous.count(app.id));
    const bool packaged=pinProgram(data,{L"other_1!app",L"No shortcut",{}});
    assert(packaged);
    assert(data.groups.size()==2 && data.groups[1].tiles.size()==2);
    std::cout << "PASS search pin, import, identity, retained settings, local re-add and shared group\n";
}

// Evaluate the move even when assertions are disabled.
static void checkProjection(bool expected) {
    if (!expected) {
        std::cerr << "Unexpected group or tile projection\n";
        std::exit(EXIT_FAILURE);
    }
}

static void checkFourColumns() {
    using namespace tis;
    // Per-group counts in the 1920 x 1040 reference, with automatic wrapping.
    vector<Group> reference;
    for (int count:{3,4,3,7,6,11,6,7,3}) {
        reference.emplace_back();
        reference.back().tiles.resize(count);
    }
    const reorder::Board full(reference,3,1920,1040);
    assert(full.columns==4 && full.limit==0);
    const int expectedColumns[]={0,0,0,1,1,2,2,3,3};
    for (size_t i=0;i<reference.size();++i)
        assert(full.blocks[i].column==expectedColumns[i]);
    for (int n:{3,4,5}) {
        Layout data;
        for (int i=0;i<4;++i) {
            data.groups.push_back({std::to_wstring(i),{},i!=0});
            for (int j=0;j<n;++j) {
                auto id=std::to_wstring(i*n+j);
                data.add(i,{id,id,{}});
            }
        }
        for (int pixels:{1920,1600,1536,1280}) {
            if ((n==5 && pixels<1920) || (n==4 && pixels<1536)) continue;
            const auto wide=static_cast<float>(pixels);
            const reorder::Board b(data.groups,n,wide,1000);
            assert(b.columns==4 && b.blocks.back().column==3 && b.step>=80);
            assert(b.tile(3,n-1).GetRight()<=wide-12);
            if (pixels==1920 && n==3) {
                assert(b.step==128 && b.pitch==456 && b.tile(3,0).X==1454);
            }
            auto draft=data;
            const auto p=b.tile(3,0);
            auto hit=b.target({p.X+8,p.Y+8},false,0,0);
            checkProjection(hit.destination==3 && hit.before==0 && b.project(draft,0,0,hit));
            assert(draft.groups.back().tiles.front().app.id==L"0");
            draft=data;
            auto heading=b.target({p.X+8,p.Y-28},true,0);
            checkProjection(heading.destination==3 && b.project(draft,0,-1,heading));
            assert(draft.groups[2].name==L"0" && draft.groups[2].columnBreak);
            const reorder::Board narrow(data.groups,n,980,800);
            assert(narrow.columns<4 && narrow.tile(3,n-1).GetRight()<980);
        }
    }
    std::cout << "PASS four group columns, reference spacing, compact hit tests and narrow fallback\n";
}

static void checkGroupSlots() {
    using namespace tis;
    for (int n:{3,4,5}) {
        Layout data;
        data.groups.push_back({L"A",{}});
        data.add(0,{L"one",L"One",{}});
        data.add(0,{L"two",L"Two",{}});
        auto board=[&] {return reorder::Board(data.groups,n,1920,1040);};
        const auto start=board();
        const float x=start.left+30, y=81, step=start.slotHeight();
        assert(start.blocks[0].bounds.Height+12==step);
        auto move=[&](int from,int col,int row) {
            const auto b=board();
            const auto dest=b.target({x+b.pitch*static_cast<float>(col),y+step*static_cast<float>(row)},true,from);
            checkProjection(b.project(data,from,-1,dest));
        };
        move(0,0,1);
        assert(board().blocks[0].bounds.Y==56+step);
        move(0,3,2);
        assert(data.groups.size()==1 && board().blocks[0].bounds.X==start.left+3*start.pitch);
        assert(board().blocks[0].bounds.Y==56+2*step);
        const reorder::Board narrow(data.groups,n,720,800);
        assert(narrow.blocks[0].column==narrow.columns-1 && board().blocks[0].column==3);
        move(0,0,0);
        assert(board().blocks[0].bounds.X==start.left && board().blocks[0].bounds.Y==56);
        auto dest=board().target({x+2*start.pitch,112+1.5f*start.step+64},false,0,1);
        checkProjection(dest.createGroup && dest.gap==1 && board().project(data,0,1,dest));
        assert(board().blocks[1].column==2 && board().blocks[1].bounds.Y==56+step);
        move(0,2,0);
        assert(board().blocks[0].column==2 && board().blocks[0].bounds.Y==56);
        assert(board().blocks[1].bounds.Y==56+step);
        move(1,2,3);
        assert(board().blocks[1].bounds.Y==56+3*step);
    }
    std::cout << "PASS sparse columns, vertical slots, filling a gap and narrow screen fallback\n";
}

static void checkReorder() {
    using namespace tis;
    Layout data;
    for (int i=0;i<6;++i) {
        data.groups.push_back({std::to_wstring(i),{},i==2 || i==4});
        for (int j=0;j<5;++j) {
            auto id=std::to_wstring(i*5+j);
            data.add(i,{id,id,{}});
        }
    }
    data.groups[0].tiles[4].scale=130;
    // The following fixed pointer coordinates assume the reference 128-pixel pitch.
    const reorder::Board original(data.groups,3,1920,1152);
    auto draft=data;
    auto target=original.target({564,165},false);
    checkProjection(original.project(draft,0,4,target));
    assert(draft.groups[2].tiles[0].app.id==L"4" && draft.groups[2].tiles[0].scale==130);
    assert(data.groups[0].tiles.size()==5 && data.groups[2].tiles[0].app.id==L"10");
    const reorder::Board next(draft.groups,3,1920,1152);
    const auto a=original.tile(2,0),b=next.tile(2,1);
    const auto middle=reorder::Positions::blend(a,b,.5f);
    assert(middle.X>a.X && middle.X<b.X);
    checkProjection(!original.project(draft,0,0,original.target({6,6},false)));
    draft=data;
    checkProjection(original.project(draft,0,0,original.target({276,165},false,0,0)));
    assert(draft.groups[0].tiles[1].app.id==L"0");
    checkProjection(original.project(draft,0,1,original.target({150,165},false,0,1)));
    assert(draft.groups[0].tiles[0].app.id==L"0");
    checkProjection(original.project(draft,0,-1,original.target({150,394},true,0)));
    assert(draft.groups[1].name==L"0");
    draft=data;
    checkProjection(original.project(draft,0,0,original.target({436,165},false)));
    assert(draft.groups[0].tiles[2].app.id==L"0");
    checkProjection(original.project(draft,0,2,original.target({93,165},false)));
    assert(draft.groups[0].tiles[0].app.id==L"0");
    checkProjection(original.project(draft,3,-1,original.target({150,394},true)));
    assert(draft.groups[1].name==L"3" && !draft.groups[1].columnBreak);
    assert(draft.groups[3].name==L"2" && draft.groups[3].columnBreak);
    draft=data;
    checkProjection(original.project(draft,4,-1,original.target({613,83},true)));
    assert(draft.groups[2].name==L"4" && draft.groups[2].columnBreak);
    assert(!draft.groups[3].columnBreak && draft.groups[5].columnBreak);
    for (int n : {3,4,5}) {
        draft=data;
        draft.groups[0].tiles.resize(n+1);
        draft.groups[2].tiles.resize(n);
        const reorder::Board start(draft.groups,n,2400,1152);
        checkProjection(start.project(draft,0,n,{2,0}));
        const reorder::Board end(draft.groups,n,2400,1152);
        assert(start.step==end.step && start.step==(n==5?107.f:128.f));
        assert(start.blocks[1].bounds.Y-end.blocks[1].bounds.Y==start.step);
        assert(end.blocks[3].bounds.Y-start.blocks[3].bounds.Y==start.step);
    }
    std::cout << "PASS insertion, independent preview, intermediate frame, column breaks and row reflow\n";
}

static void checkLastTile() {
    using namespace tis;
    Layout data;
    data.groups={{L"A",{}},{L"B",{},true},{L"C",{}},{L"Empty",{},true}};
    data.add(0,{L"one",L"One",{}});
    data.add(1,{L"two",L"Two",{}});
    data.add(2,{L"three",L"Three",{}});
    data.groups[1].tiles[0].scale=135;
    const reorder::Board board(data.groups,3,1600,1152);
    auto draft=data;
    checkProjection(board.project(draft,1,0,{0,0}));
    assert(draft.groups.size()==3 && draft.index(L"B")==-1);
    assert(draft.groups[1].name==L"C" && draft.groups[1].columnBreak);
    assert(draft.groups[2].name==L"Empty" && draft.groups[2].tiles.empty());
    assert(draft.groups[0].tiles[0].app.id==L"two" && draft.groups[0].tiles[0].scale==135);
    reorder::Positions start(data.groups,board);
    const reorder::Positions end(draft.groups,reorder::Board(draft.groups,3,1600,1152));
    start.advance(end,.5f);
    start.advance(reorder::Positions(data.groups,board),1.f);
    assert(start.lookup(data.groups[1],-1).X==board.blocks[1].bounds.X);
    assert(data.groups.size()==4 && data.groups[1].tiles.size()==1);
    draft=data;
    draft.move(0,0,2,1);
    assert(draft.groups.size()==3 && draft.groups.front().name==L"B" && !draft.groups.front().columnBreak);
    assert(draft.groups[1].tiles[1].app.id==L"one");
    draft=data;
    draft.move(1,0,1,1);
    assert(draft.groups.size()==4 && draft.groups[1].tiles[0].app.id==L"two");
    for (const PointF& p:{PointF(120,30),PointF(600,800)}) {
        draft=data;
        const auto dest=board.target(p,false,1,0);
        checkProjection(dest.createGroup && board.project(draft,1,0,dest));
        assert(draft.groups.size()==4 && draft.index(L"B")==-1);
        assert(draft.groups.at(draft.index(L"New group")).tiles[0].app.id==L"two");
    }
    std::cout << "PASS last tile, column inheritance, existing or new destinations and cancellation\n";
}

static void checkNewGroup() {
    using namespace tis;
    Layout data;
    for (int i=0;i<4;++i) {
        data.groups.push_back({std::to_wstring(i),{},i==2});
        for (int j=0;j<5;++j) {
            auto id=std::to_wstring(i*5+j);
            data.add(i,{id,id,{}});
        }
    }
    data.groups[2].tiles[4].scale=135;
    const reorder::Board board(data.groups,3,1920,1152);
    Layout draft;
    auto project=[&](const PointF& p) -> const Layout& {
        draft=data;
        const auto dest=board.target(p,false,2,4);
        checkProjection(dest.createGroup && board.project(draft,2,4,dest));
        const auto& group=draft.groups[dest.before];
        assert(group.name==L"New group" && group.tiles.size()==1);
        assert(group.tiles[0].app.id==L"14" && group.tiles[0].scale==135);
        assert(draft.groups[draft.index(L"2")].tiles.size()==4 && data.groups[2].tiles.size()==5);
        const reorder::Board next(draft.groups,3,1920,1152);
        assert(next.blocks[dest.before].column==dest.destination);
        assert(next.blocks[draft.index(L"2")].column==1);
        return draft;
    };
    assert(project({200,30}).index(L"New group")==0);
    assert(project({200,370}).index(L"New group")==1);
    assert(project({200,880}).index(L"New group")==2);
    const auto& top=project({600,30});
    assert(top.groups[2].columnBreak && !top.groups[3].columnBreak);
    assert(project({1100,300}).groups[4].columnBreak);
    const auto cell=board.target({410,290},false,2,4);
    assert(!cell.createGroup && cell.destination==0 && cell.before==5);
    assert(board.target({25,800},false,2,4).destination<0);
    assert(board.target({500,800},false,2,4).destination<0);
    // A tile that comes from no group goes to the same places, with its own size.
    auto widget=newTile({L"widget:Forecast",L"Forecast",{}});
    assert(widget.width==1 && widget.height==1);
    widget.width=widget.height=2;
    const auto receive=[&](const reorder::Board& on,const PointF& p,const Layout& before) {
        draft=before;
        const bool taken=on.receive(draft,widget,p);
        const auto* tile=draft.find(widget.app.id);
        checkProjection(taken==(tile!=nullptr) && (!tile || (tile->width==2 && tile->height==2)));
        assert(taken || draft.groups.size()==before.groups.size());
        return taken;
    };
    draft=data;
    assert(receive(board,{100,700},data) && draft.groups.size()==data.groups.size() && draft.groups[1].tiles.size()==6);
    assert(draft.groups[1].tiles[5].app.id==widget.app.id && reorder::places(draft.groups[1].tiles,3)[5]==6);
    assert(draft.groups[2].position.cell<0); // The groups that arranged themselves still do.
    assert(receive(board,{100,180},data) && draft.groups[0].tiles[0].app.id==widget.app.id);
    assert(receive(board,{1100,300},data) && draft.groups.size()==data.groups.size()+1);
    assert(draft.groups.back().tiles.size()==1 && draft.groups.back().columnBreak);
    assert(!receive(board,{25,800},data) && !receive(board,{500,800},data));
    assert(receive(reorder::Board({},3,1920,1152),{300,300},{}) && draft.groups.size()==1 && draft.groups[0].name==L"New group");
    data.groups[0].name=L"new group";
    const auto dest=board.target({600,900},false,2,4);
    checkProjection(board.project(data,2,4,dest));
    assert(data.groups.back().name==L"New group 2");
    std::cout << "PASS empty space, group names, columns, tile identity, vacant cells and tiles from outside\n";
}

// Every group inside the board, and no group over another.
static void checkBoard(const tis::reorder::Board& board) {
    using tis::reorder::Board;
    for (size_t i=0;i<board.blocks.size();++i) {
        const auto& a=board.blocks[i];
        assert(a.bounds.X>=board.left && a.bounds.GetRight()<=board.right);
        for (size_t j=0;j<i;++j) assert(!Board::overlaps(a.bounds,board.blocks[j].bounds));
    }
}
// The ways the menu may scroll, and what the board does where it may not.
static void checkScrolling() {
    using namespace tis;
    using namespace tis::reorder;
    const Gdiplus::SizeF screen{1920,1040};
    const auto groups=[](int count,int tiles,bool ownColumn) {
        vector<Group> result;
        for (int i=0;i<count;++i) {
            result.push_back({L"G"+std::to_wstring(i),{}});
            result.back().column=ownColumn?i:0;
            result.back().tiles.resize(static_cast<size_t>(tiles));
        }
        return result;
    };
    // Six groups, each given a column, on a screen that shows four.
    const auto six=groups(6,2,true);
    const Board stacked(six,3,screen,-1);
    assert(stacked.columns==4 && stacked.reach==0);
    // Unless the menu scrolls sideways, the columns past the screen stand under the last one.
    assert(stacked.blocks[4].column==3 && stacked.blocks[5].column==3 && stacked.blocks[5].bounds.Y>stacked.blocks[4].bounds.Y);
    checkBoard(stacked);
    const Board wideBoard(six,3,screen,-1,{true,true});
    for (int i=0;i<6;++i) {
        assert(wideBoard.blocks[i].column==i && wideBoard.blocks[i].bounds.Y==wideBoard.blocks[0].bounds.Y);
        assert(wideBoard.blocks[i].bounds.X==wideBoard.left+static_cast<float>(i)*wideBoard.pitch);
        // What the screen shows is the same either way.
        if (i<4) assert(wideBoard.blocks[i].bounds.Equals(stacked.blocks[i].bounds));
    }
    assert(wideBoard.step==stacked.step && wideBoard.limit==0 && wideBoard.reach==wideBoard.blocks[5].bounds.GetRight()+24-screen.Width && wideBoard.reach>0);
    checkBoard(wideBoard);
    // A menu that fits does not scroll, whatever it may do.
    const Board little(groups(3,2,true),3,screen,-1,{true,true});
    assert(little.reach==0 && little.limit==0);
    // Five groups of two rows in one column: more than the screen is high.
    const auto tall=groups(5,6,false);
    const Board downward(tall,3,screen,-1);
    assert(downward.limit>0 && downward.blocks[4].column==0);
    // Where the menu may not scroll down, a full column continues in the next one, at the same size.
    const auto onward=Board::fitted(tall,3,screen,-1,{false,false});
    assert(onward.limit<=0 && onward.step==downward.step && onward.blocks[0].column==0 && onward.blocks[4].column>0);
    for (const auto& block:onward.blocks) assert(block.bounds.GetBottom()<=screen.Height && block.bounds.GetRight()<=screen.Width);
    checkBoard(onward);
    // Thirty such groups do not fit the four columns of the screen.
    const auto many=groups(30,6,false);
    // Sideways, the columns go on to the right and nothing gets smaller.
    const auto across=Board::fitted(many,3,screen,-1,{false,true});
    assert(across.limit<=0 && across.step==downward.step && across.reach>0 && across.blocks.back().column>3);
    checkBoard(across);
    // With no scrolling at all, the tiles get smaller until everything is on screen.
    const auto fitted=Board::fitted(many,3,screen,-1,{false,false});
    assert(fitted.limit<=0 && fitted.reach==0 && fitted.step<downward.step && fitted.step>=24);
    for (const auto& block:fitted.blocks) assert(block.bounds.GetBottom()<=screen.Height && block.bounds.GetRight()<=screen.Width);
    checkBoard(fitted);
    // On a small screen, groups given far columns pile up in the last one on screen. When the
    // smallest tiles are not enough, they give up their columns and fill them one after another.
    {
        auto piled=groups(12,2,false);
        for (int i=0;i<14;++i) {
            piled.push_back({L"F"+std::to_wstring(i),{}});
            piled.back().column=1+i;
            piled.back().tiles.resize(2);
        }
        const Gdiplus::SizeF compact{1024,768};
        const Board kept(piled,3,compact,-1,{false,false},24.f);
        assert(kept.limit>0 && !kept.packed);
        const auto all=Board::fitted(piled,3,compact,-1,{false,false});
        assert(all.packed && all.limit<=0 && all.reach==0 && all.step>=24);
        for (const auto& block:all.blocks) assert(block.bounds.GetBottom()<=compact.Height && block.bounds.GetRight()<=compact.Width);
        checkBoard(all);
        // Where they fit, the places they were given are kept.
        assert(!Board::fitted(piled,3,screen,-1,{false,false}).packed || Board(piled,3,screen,-1,{false,false},24.f).limit>0);
    }
    // Scrolling down, the same groups keep their size and their column.
    const auto scrolled=Board::fitted(many,3,screen,-1,{true,false});
    assert(scrolled.step==downward.step && scrolled.limit>0 && scrolled.blocks.back().column==0);
    // A menu that is resized keeps the size of its tiles, and shows more groups as it gets wider. A
    // full screen shows four as soon as it can, with smaller tiles.
    int shown=1;
    for (int wide=470;wide<=2400;wide+=10) {
        const auto steady=Board::fitted(six,3,{static_cast<float>(wide),800},-1,{true,false},true);
        assert(steady.step==128 && steady.columns>=shown);
        checkBoard(steady);
        shown=steady.columns;
    }
    assert(shown>=4);
    const auto filled=Board::fitted(six,3,{1500,800},-1,{true,false});
    assert(filled.columns==4 && filled.step<128 && Board::fitted(six,3,{1500,800},-1,{true,false},true).columns<4);
    // They still get smaller for one group to fit, or where the menu may not scroll.
    assert(Board::fitted(six,3,{400,800},-1,{true,false},true).step<128);
    const auto still=Board::fitted(many,3,{1500,800},-1,{false,false},true);
    assert(still.limit<=0 && still.reach==0 && still.step<128);
    checkBoard(still);
    // In the menu: the tiles follow the board sideways, and what passes under the side bar cannot be clicked.
    layout=Layout{};
    layout.groups=six;
    for (auto& group:layout.groups) for (size_t i=0;i<group.tiles.size();++i) group.tiles[i].app.id=group.name+L"."+std::to_wstring(i);
    width=1920;height=1040;dpi=1;offset=0;sideways=0;
    arrangeHits();
    const auto first=[] {for (const auto& hit:hits) if (hit.kind==TileHit && hit.group==0 && hit.index==0) return hit.rect;return RectF{};};
    const auto home=first();
    assert(reach>0 && limit==0 && home.X==margin && at({home.X+10,home.Y+10}).kind==TileHit);
    sideways=100;
    arrangeHits();
    assert(first().X==home.X-100 && first().Y==home.Y && at({home.X-90,home.Y+10}).kind==Nothing && at({home.X+2,home.Y+10}).kind==TileHit);
    sideways=1e6f;
    arrangeHits();
    assert(sideways==reach);
    // The last column is then on screen.
    for (const auto& hit:hits) if (hit.kind==TileHit && hit.group==5) assert(hit.rect.X>=rail && hit.rect.GetRight()<=width);
    layout.style.scrollHorizontal=false;
    arrangeHits();
    assert(reach==0 && sideways==0 && first().X==home.X);
    layout=Layout{};
    sideways=0;
    std::cout << "PASS scrolling: sideways columns, stacking, next column, smaller tiles, packing, hits and the side bar\n";
}
static void checkFlexibleLayout() {
    using namespace tis;
    using namespace tis::reorder;
    auto group=[](PCWSTR name,int count,GroupPosition pos) {
        Group g{name,{}};
        g.position=pos;
        for (int i=0;i<count;++i) {
            const auto id=g.name+std::to_wstring(i);
            g.tiles.push_back({{id,id,{}},id,{}});
        }
        return g;
    };
    const auto verify=checkBoard;
    for (int n:{3,4,5}) {
        Layout data;
        data.groups={group(L"A",1,{0}),group(L"B",2,{n,0,1}),group(L"C",n+1,{2*n,0,2})};
        const Board b(data.groups,n,1920,1040);
        verify(b);
        assert(b.blocks[0].bounds.Width==b.step-4 && b.blocks[1].bounds.Width==2*b.step-4);
        assert(b.blocks[2].bounds.Width==b.span);
        // Within its own width a group takes the tile dropped beside its last one.
        const auto joined=b.tileTarget({b.left+b.step+8,160},-1,-1);
        assert(joined.destination==0 && joined.vacant && joined.slot==1 && joined.before==1);
        // Past that width the space is free, and a tile dropped there starts a group.
        assert(b.tileTarget({b.left+static_cast<float>(n)*b.step+8,160},-1,-1).destination<0);
        const auto dest=b.target({b.left+b.step+25,81+2*b.slotHeight()},true,2);
        auto draft=data;
        checkProjection(b.project(draft,2,-1,dest));
        const Board next(draft.groups,n,1920,1040);
        verify(next);
        const auto& c=next.blocks[draft.index(L"C")].bounds;
        assert(c.X==b.left+b.step && c.Y==Board::top+2*b.slotHeight());
        const auto lastCell=static_cast<int>((b.right-b.left-b.blocks[0].bounds.Width)/b.step);
        for (int cell=0;cell<=lastCell;++cell) {
            const auto x=b.left+static_cast<float>(cell)*b.step;
            const auto empty=b.target({x+25,81+3*b.slotHeight()},true,0);
            assert(empty.destination>=0 && b.horizontal(empty.place)==x);
        }
        assert(next.blocks[draft.index(L"B")].place==b.blocks[1].place);
        assert(next.blocks[draft.index(L"A")].place==b.blocks[0].place);
        const auto beside=b.target({b.left+b.step+25,81},true,1);
        draft=data;
        checkProjection(b.project(draft,1,-1,beside));
        const Board closer(draft.groups,n,1920,1040);
        verify(closer);
        assert(closer.blocks[draft.index(L"B")].bounds.X==b.left+b.step+b.gutter);
        assert(closer.blocks[draft.index(L"C")].place==b.blocks[2].place);
    }
    Layout data;
    data.groups={group(L"First",1,{0}),group(L"Second",1,{1,0,1}),
                 group(L"Below",1,{0,1,0,1}),group(L"Far",1,{8,3,2,3}),
                 group(L"Lift",4,{6,0,2})};
    const Board initial(data.groups,3,1920,1040);
    verify(initial);
    const auto target=initial.target({111,81},true,4);
    auto draft=data;
    checkProjection(initial.project(draft,4,-1,target));
    const Board pushed(draft.groups,3,1920,1040);
    verify(pushed);
    const auto atName=[&](PCWSTR name) {return pushed.blocks[draft.index(name)].bounds;};
    assert(atName(L"Lift").X==initial.left && atName(L"Lift").Y==Board::top);
    assert(atName(L"First").X==initial.left+initial.pitch);
    assert(atName(L"Below").X==atName(L"First").X && atName(L"Second").X>atName(L"First").GetRight());
    assert(atName(L"Far").X==initial.blocks[3].bounds.X && atName(L"Far").Y==initial.blocks[3].bounds.Y);
    Positions moving(data.groups,initial);
    const Positions final(draft.groups,pushed);
    moving.advance(final,.5f);
    assert(moving.lookup(data.groups[0],0).X==initial.left+initial.pitch*.5f);
    moving.advance(Positions(data.groups,initial),1.f);
    assert(moving.lookup(data.groups[0],0).X==initial.left && data.groups[0].position.cell==0);
    const auto secondX=atName(L"Second").X;
    draft.remove(draft.index(L"First"),L"First0");
    const Board hole(draft.groups,3,1920,1040);
    assert(hole.blocks[draft.index(L"Second")].bounds.X==secondX);
    for (const int widthPixels:{640,800,1024,1280,1600,1920})
        verify(Board(draft.groups,3,static_cast<float>(widthPixels),800));

    data.groups={group(L"Edge",3,{9,0,3}),group(L"Drop",3,{0})};
    const Board wide(data.groups,3,1920,1040);
    checkProjection(wide.project(data,1,-1,wide.target({1479,81},true,1)));
    const Board edge(data.groups,3,1920,1040);
    verify(edge);
    assert(edge.blocks[data.index(L"Edge")].bounds.Y==Board::top+wide.slotHeight());

    data.groups={group(L"Small",1,{0}),group(L"Next",1,{1,0,1}),group(L"Source",2,{6,0,2})};
    const Board before(data.groups,3,1920,1040);
    checkProjection(before.project(data,2,0,{0,1}));
    const Board expanded(data.groups,3,1920,1040);
    verify(expanded);
    assert(expanded.blocks[0].bounds.Width==2*before.step-4);
    assert(expanded.blocks[1].bounds.X==before.left+2*before.step+before.gutter);
    assert(expanded.blocks[2].place==before.blocks[2].place);
    std::cout << "PASS dynamic widths, tile snap, multi-row push, animated chain, holes and overflow\n";
}

static void checkRowAlignment() {
    using namespace tis;
    using namespace tis::reorder;
    auto group=[](PCWSTR name,int count,GroupPosition pos) {
        Group g{name,{}};
        g.position=pos;
        for (int i=0;i<count;++i) {
            const auto id=g.name+std::to_wstring(i);
            g.tiles.push_back({{id,id,{}},id,{}});
        }
        return g;
    };
    for (int n:{3,4,5}) for (const float viewWidth:{1280.f,1600.f,1920.f}) {
        // A two-row group on the left puts Low between the regular slots.
        // Moved starts on the slot just above, then just below that row.
        const GroupPosition low{0,2,0,1};
        for (const int slot:{1,2}) for (const float jitter:{-20.f,0.f,20.f}) {
            Layout data;
            data.groups={group(L"Tall",n+1,{0}),group(L"Low",n,low),
                         group(L"Top",n,{n,0,1}),group(L"Moved",n,{n,slot,1,slot})};
            const Board b(data.groups,n,viewWidth,1040);
            if (b.columns<2) continue; // No room beside the left column.
            const auto& from=b.blocks[3].bounds;
            const auto dest=b.target({from.X+25,b.blocks[1].bounds.Y+25+jitter},true,3);
            if (dest.place.rows!=low.rows || dest.place.headers!=low.headers)
                std::cerr << "Row unreachable: " << n << " tiles, width " << viewWidth << ", slot " << slot
                          << ", jitter " << jitter << '\n';
            checkProjection(dest.place==GroupPosition{n,low.rows,1,low.headers});
            auto draft=data;
            checkProjection(b.project(draft,3,-1,dest));
            const Board next(draft.groups,n,viewWidth,1040);
            assert(next.blocks[draft.index(L"Moved")].bounds.Y==next.blocks[draft.index(L"Low")].bounds.Y);
            for (const auto name:{L"Tall",L"Low",L"Top"})
                assert(next.blocks[draft.index(name)].place==b.blocks[data.index(name)].place);
            // The foot of Tall stays a usable row when nothing is under it.
            data.groups.erase(data.groups.begin()+1);
            const Board open(data.groups,n,viewWidth,1040);
            const auto atFoot=open.target({from.X+25,b.blocks[1].bounds.Y+25+jitter},true,2);
            checkProjection(atFoot.place==GroupPosition{n,low.rows,1,low.headers});
        }
    }
    // A neighbour's row must not cut through the group under the pointer.
    Layout data;
    data.groups={group(L"Tall",4,{0}),group(L"Under",3,{3,1,1,1}),group(L"Moved",3,{6,0,2})};
    const Board b(data.groups,3,1920,1040);
    const auto below=b.target({b.blocks[1].bounds.X+25,b.top+2*b.slotHeight()-40+25},true,2);
    checkProjection(below.place==GroupPosition{3,2,1,2});
    std::cout << "PASS shared rows between columns, short vertical moves and uncut neighbours\n";
}

// A tile of a group of the menu may span several places, in a rectangle from its own.
static void checkTileSizes() {
    using namespace tis;
    using namespace tis::reorder;
    const auto tile=[](PCWSTR id,int wide=1,int tall=1,int gap=0) {
        Tile t{{id,id,{}},id,{}};
        t.width=wide;t.height=tall;t.skip=gap;
        return t;
    };
    // Every tile within the width of its group, none on another, and what is stored is what is shown.
    const auto sound=[](const vector<Tile>& tiles,int across) {
        const auto at=places(tiles,across);
        for (size_t i=0;i<at.size();++i) {
            const auto size=spanOf(tiles[i],across);
            if (at[i]%across+size.across>across || (i && at[i]<=at[i-1])) return false;
            for (size_t j=0;j<i;++j) if (overlap(at[i],size,at[j],spanOf(tiles[j],across),across)) return false;
        }
        auto seated=tiles;
        seat(seated,at);
        return places(seated,across)==at;
    };
    // A wide tile that the end of the row cannot hold starts the next row.
    vector<Tile> group{tile(L"a"),tile(L"b"),tile(L"w",2,1)};
    assert((places(group,3)==vector<int>{0,1,3}) && sound(group,3));
    // The tiles that follow a tall one go beside it, then under the row it started on.
    group={tile(L"t",1,2),tile(L"a"),tile(L"b"),tile(L"c"),tile(L"d")};
    assert((places(group,3)==vector<int>{0,1,2,4,5}) && sound(group,3));
    group={tile(L"B",2,2),tile(L"a"),tile(L"b"),tile(L"c")};
    assert((places(group,3)==vector<int>{0,2,5,6}) && sound(group,3));
    // The largest tile takes three rows of a group three wide.
    group={tile(L"B",3,3),tile(L"a")};
    assert((places(group,3)==vector<int>{0,9}) && sound(group,3));
    // No wider than its group.
    group={tile(L"B",3,1),tile(L"a")};
    assert((places(group,2)==vector<int>{0,2}) && sound(group,2));
    // Empty places count from the tile before. A row that a tall tile reaches is not empty and
    // keeps its room; a row that nothing reaches takes none.
    group={tile(L"t",1,3),tile(L"a",1,1,4)};
    assert((places(group,3)==vector<int>{0,5}) && sound(group,3));
    group={tile(L"a"),tile(L"b",1,1,7)};
    assert((places(group,3)==vector<int>{0,5}) && sound(group,3));
    group={tile(L"t",1,2),tile(L"a",1,1,9)};
    assert((places(group,3)==vector<int>{0,7}) && sound(group,3));

    // On the board: the rectangle of a tile covers its places and the gaps between them, and its
    // group is as wide and as tall as its tiles reach.
    const int n=4;
    Layout data;
    data.groups={{L"G",{tile(L"B",2,2),tile(L"a"),tile(L"b")}}};
    const auto board=[&] {return Board(data.groups,n,1920,1040);};
    {
        const auto b=board();
        const auto big=b.tile(0,0),first=b.tile(0,1),second=b.tile(0,2);
        assert(big.Width==2*b.step-4 && big.Height==2*b.step-4 && first.Width==b.step-4 && first.Height==b.step-4);
        assert(first.X==big.X+2*b.step && first.Y==big.Y && second.X==big.X+3*b.step);
        assert(b.blocks[0].bounds.Width==4*b.step-4 && Board::rows(b.blocks[0])==2);
        assert(!big.IntersectsWith(first) && !big.IntersectsWith(second) && !first.IntersectsWith(second));
    }
    // The middle of a place of the group.
    const auto point=[&](int place) {
        const auto b=board();
        const auto& r=b.blocks[0].bounds;
        return PointF{r.X+(static_cast<float>(place%n)+.5f)*b.step,r.Y+56+(static_cast<float>(place/n)+.5f)*b.step};
    };
    const auto shown=[&] {
        wstring text;
        const auto at=places(data.groups[0].tiles,n);
        for (size_t i=0;i<at.size();++i) text+=data.groups[0].tiles[i].app.id+std::to_wstring(at[i])+L" ";
        return text;
    };
    const auto drop=[&](int i,int place) {
        const auto b=board();
        return b.project(data,0,i,b.target(point(place),false,0,i));
    };
    assert(shown()==L"B0 a2 b3 ");
    // A tile of one place under the large one: the place is free, nothing else moves.
    auto target=board().target(point(6),false,0,1);
    assert(target.vacant && target.slot==6);
    checkProjection(drop(1,6));
    assert(shown()==L"B0 b3 a6 ");
    // The large tile is aimed by its top left place. On places that are all free it lands there
    // and nothing else moves; the rows it leaves stay, for other tiles still reach them.
    target=board().target(point(8),false,0,0);
    assert(target.vacant && target.slot==8);
    checkProjection(drop(0,8));
    assert(shown()==L"b3 a6 B8 ");
    // One of the places it would cover is taken: it is not a free landing.
    target=board().target(point(5),false,0,2);
    assert(!target.vacant);
    // Too near the right edge to fit, it is aimed one place to the left.
    target=board().target(point(15),false,0,2);
    assert(target.vacant && target.slot==14);
    // On its own place nothing changes.
    checkProjection(!drop(2,8));
    assert(shown()==L"b3 a6 B8 ");
    // Whatever tile is dropped on whatever place, the group stays sound and loses no tile.
    const vector<Tile> mixed{tile(L"B",2,2),tile(L"a"),tile(L"t",1,3),tile(L"w",3,1),tile(L"b"),tile(L"c",2,1),tile(L"d",1,1,3)};
    assert(sound(mixed,n));
    for (int i=0;i<static_cast<int>(mixed.size());++i) for (int place=0;place<9*n;++place) {
        data.groups={{L"G",mixed}};
        const auto b=board();
        b.project(data,0,i,b.target(point(place),false,0,i));
        size_t count=0;
        for (const auto& g:data.groups) {
            assert(sound(g.tiles,n));
            count+=g.tiles.size();
        }
        assert(count==mixed.size());
    }

    // In a folder the tiles follow one another, with no empty place by choice: a tile takes the
    // next place where it fits. The rows count the tiles that start on them.
    const auto inFolder=[](const vector<Tile>& tiles,int across) {
        const auto at=flow(tiles,across);
        for (size_t i=0;i<at.size();++i) {
            const auto size=spanOf(tiles[i],across);
            if (at[i]%across+size.across>across || (i && at[i]<=at[i-1])) return false;
            for (size_t j=0;j<i;++j) if (overlap(at[i],size,at[j],spanOf(tiles[j],across),across)) return false;
        }
        // Taken apart by rows and put together again, the tiles stand where they stood.
        return flow(join(split(tiles,across),across),across)==at;
    };
    vector<Tile> inside{tile(L"t",1,2),tile(L"a"),tile(L"b"),tile(L"c"),tile(L"d")};
    assert((flow(inside,3)==vector<int>{0,1,2,4,5}) && (wrap(inside,3)==vector<int>{3,2}) && inFolder(inside,3));
    // A wide tile that the end of the row cannot hold starts the next row by itself.
    inside={tile(L"a"),tile(L"b"),tile(L"w",2,1),tile(L"c")};
    assert((flow(inside,3)==vector<int>{0,1,3,5}) && (wrap(inside,3)==vector<int>{2,2}) && inFolder(inside,3));
    assert(!join(split(inside,3),3)[2].newRow);
    // A tile that starts a row early keeps doing so.
    inside[3].newRow=true;
    assert((flow(inside,3)==vector<int>{0,1,3,6}) && (wrap(inside,3)==vector<int>{2,1,1}) && inFolder(inside,3));
    assert(join(split(inside,3),3)[3].newRow);
    // A row that only a taller tile reaches has no tile of its own.
    inside={tile(L"B",3,2),tile(L"a")};
    assert((flow(inside,3)==vector<int>{0,6}) && (wrap(inside,3)==vector<int>{1,0,1}) && inFolder(inside,3));
    // The board of an open folder: the group is as wide and as tall as its tiles reach.
    data.groups={{L"",{tile(L"w",2,1),tile(L"a"),tile(L"b"),tile(L"c")}}};
    const auto open=[&] {return Board(data.groups,3,128.f,Gdiplus::SizeF(900,900));};
    {
        const auto b=open();
        assert(b.inFolder && (b.blocks[0].lines==vector<int>{2,2}) && (b.blocks[0].reach==vector<int>{3,2}));
        assert(b.tile(0,0).Width==2*b.step-4 && b.tile(0,1).X==b.tile(0,0).X+2*b.step && b.tile(0,2).Y==b.tile(0,0).Y+b.step);
        assert(b.blocks[0].bounds.Width==3*b.step-4);
    }
    // A point of the group, counted in places from its first one.
    const auto within=[&](float along,float below) {
        const auto b=open();
        const auto& r=b.blocks[0].bounds;
        return PointF{r.X+along*b.step,r.Y+56+below*b.step};
    };
    const auto move=[&](int i,const PointF& p) {
        const auto b=open();
        return b.project(data,0,i,b.target(p,false,0,i));
    };
    const auto order=[&] {
        wstring text;
        const auto at=flow(data.groups[0].tiles,3);
        for (size_t i=0;i<at.size();++i) text+=data.groups[0].tiles[i].app.id+std::to_wstring(at[i])+L" ";
        return text;
    };
    assert(order()==L"w0 a2 b3 c4 ");
    // Before the wide tile: the row is then too long by one, and its last tile goes on to the next row.
    checkProjection(move(3,within(.1f,.5f)));
    assert(order()==L"c0 w1 a3 b4 ");
    // The wide tile spans two places and gives way once the pointer has crossed a quarter of
    // it: half a place, no sooner.
    checkProjection(!move(0,within(1.4f,.5f)));
    assert(order()==L"c0 w1 a3 b4 ");
    checkProjection(move(0,within(1.6f,.5f)));
    assert(order()==L"w0 c2 a3 b4 ");
    checkProjection(move(1,within(.9f,.5f)));
    assert(order()==L"c0 w1 a3 b4 ");
    // Whatever tile is dropped wherever in the folder, its group stays sound and loses no tile.
    const vector<Tile> packed{tile(L"B",2,2),tile(L"a"),tile(L"t",1,3),tile(L"w",3,1),tile(L"b"),tile(L"c",2,1),tile(L"d")};
    assert(inFolder(packed,3));
    for (int i=0;i<static_cast<int>(packed.size());++i) for (int row=0;row<21;++row) for (int column=0;column<8;++column) {
        const float below=-.4f+.45f*static_cast<float>(row),along=.1f+.4f*static_cast<float>(column);
        data.groups={{L"",packed}};
        const auto b=open();
        const auto& r=b.blocks[0].bounds;
        b.project(data,0,i,b.target(PointF{r.X+along*b.step,r.Y+56+below*b.step},false,0,i));
        size_t count=0;
        for (const auto& g:data.groups) {
            assert(inFolder(g.tiles,3));
            count+=g.tiles.size();
        }
        assert(count==packed.size());
    }

    // The zoom counts one place. At the limit of its size the icon spans the smaller side of
    // the tile, and never more: one percent over changes nothing, one under leaves a margin.
    Appearance style;
    for (int across=1;across<=largestSpan;++across) for (int tall=1;tall<=largestSpan;++tall) {
        Tile sized=tile(L"s",across,tall);
        const int most=100*std::min(across,tall);
        assert(zoomLimit(sized)==most);
        const Gdiplus::SizeF room(static_cast<float>(across)*128-4,static_cast<float>(tall)*128-4);
        const Span size{across,tall};
        const auto full=fitIcon(most,64,64,room,size),over=fitIcon(most+1,64,64,room,size),under=fitIcon(most-1,64,64,room,size);
        const float side=full.width*room.Width,smaller=std::min(room.Width,room.Height);
        assert(std::abs(side-full.height*room.Height)<.01f);
        assert(std::abs(side-smaller)<.01f);
        assert(over.width==full.width && over.height==full.height && over.maxX==full.maxX && over.maxY==full.maxY);
        assert(under.width<full.width && under.height<full.height);
        assert(fitIcon(300,64,64,room,size).width==full.width);
        // No room left along the smaller side, and what is left along the other one is real.
        assert((room.Width<=room.Height?full.maxX:full.maxY)==0);
        for (int zoom=20;zoom<=300;++zoom) {
            const auto fit=fitIcon(zoom,64,48,room,size);
            assert(fit.width>0 && fit.width<=1.00001f && fit.height>0 && fit.height<=1.00001f && fit.maxX>=0 && fit.maxY>=0);
            for (const int sign:{-1,1}) {
                const float cx=.5f+static_cast<float>(sign*fit.maxX)*.005f,cy=.5f+static_cast<float>(sign*fit.maxY)*.005f;
                assert(cx-fit.width/2>=-.00001f && cx+fit.width/2<=1.00001f && cy-fit.height/2>=-.00001f && cy+fit.height/2<=1.00001f);
            }
        }
        // The zoom a tile keeps past its most is drawn at the limit.
        sized.scale=most+1;
        assert(iconZoom(style,sized)==most);
        sized.scale=most;
        assert(iconZoom(style,sized)==most);
        sized.scale=most-1;
        assert(iconZoom(style,sized)==most-1);
    }
    // A tile of one place is drawn exactly as before there were sizes.
    for (int zoom=20;zoom<=300;++zoom) for (const unsigned tall:{16u,48u,64u}) {
        const auto before=fitIcon(zoom,64,tall),now=fitIcon(zoom,64,tall,{124,124},{1,1});
        assert(before.width==now.width && before.height==now.height && before.maxX==now.maxX && before.maxY==now.maxY);
    }
    // A folder that shows its contents keeps its own limit for one place, times its smaller side.
    Tile folder=tile(L"f",2,3);
    folder.children={tile(L"c0"),tile(L"c1")};
    assert(zoomLimit(folder)==2*(10000/contentsPercent));
    folder.image=L"picture.png";
    assert(zoomLimit(folder)==200);
    std::cout << "PASS tile sizes: places of wide and tall tiles in the menu and in a folder, landing, sound groups, icon at the limits of the zoom\n";
}

static void checkEmptyPlaces() {
    using namespace tis;
    using namespace tis::reorder;
    const auto tiles=[](std::initializer_list<PCWSTR> ids) {
        vector<Tile> result;
        for (const auto id:ids) result.push_back({{id,id,{}},id,{}});
        return result;
    };
    // A group in reading order, with an underscore for each empty place.
    const auto picture=[](const vector<Tile>& group,int across) {
        wstring text;
        const auto at=places(group,across);
        int next=0;
        for (size_t i=0;i<at.size();++i) {
            text.append(static_cast<size_t>(at[i]-next),L'_');
            text+=group[i].app.id;
            next=at[i]+1;
        }
        return text;
    };
    // Empty places come before the tile that stores them. A row left empty takes no room.
    auto stored=tiles({L"a",L"b",L"c"});
    stored[1].skip=1;stored[2].skip=7;
    assert((places(stored,3)==vector<int>{0,2,4}));
    stored[0].skip=5;
    assert((places(stored,3)==vector<int>{2,4,6}));

    const int n=4;
    Layout data;
    data.groups={{L"G",tiles({L"a",L"b",L"c"})},{L"S",tiles({L"p",L"q",L"r"}),true}};
    const auto board=[&] {return Board(data.groups,n,1920,1040);};
    // A point of a place of a group: "along" is how far across the place, from 0 to 1.
    const auto point=[&](int g,int place,float along=.5f) {
        const auto b=board();
        const auto& r=b.blocks[g].bounds;
        return PointF{r.X+(static_cast<float>(place%n)+along)*b.step,r.Y+56+(static_cast<float>(place/n)+.5f)*b.step};
    };
    const auto drop=[&](int g,int i,const PointF& p) {
        const auto b=board();
        return b.project(data,g,i,b.target(p,false,g,i));
    };
    const auto& group=data.groups[0].tiles;
    const auto& other=data.groups[1].tiles;
    // One place further than the last tile: it lands there and an empty place stays behind it.
    const auto start=board();
    auto vacant=start.target(point(0,3),false,0,2);
    assert(vacant.destination==0 && vacant.vacant && vacant.slot==3 && !vacant.createGroup);
    checkProjection(drop(0,2,point(0,3)));
    assert(picture(group,n)==L"ab_c" && group[2].skip==1);
    const auto wide=board();
    assert(wide.tile(0,2).X==wide.blocks[0].bounds.X+3*wide.step && wide.blocks[0].bounds.Width==4*wide.step-4);
    assert(wide.tile(0,1).X==start.tile(0,1).X);
    // On the empty place: nothing else moves, and the place it leaves stays empty.
    checkProjection(drop(0,1,point(0,2)));
    assert(picture(group,n)==L"a_bc" && group[1].skip==1 && group[2].skip==0);
    // On its own place nothing changes.
    checkProjection(!drop(0,1,point(0,2)));
    assert(picture(group,n)==L"a_bc");
    // On the edge of a tile it is an insertion, as before: the rest shifts by one place, the
    // empty place stays, and the group the tile comes from closes up.
    auto edge=board().target(point(0,2,.1f),false,1,1);
    assert(edge.destination==0 && !edge.vacant && edge.slot==2 && edge.before==1);
    checkProjection(drop(1,1,point(0,2,.1f)));
    assert(picture(group,n)==L"a_qbc" && picture(other,n)==L"pr");
    assert(board().blocks[0].bounds.Height==2*board().step+Board::headerStep-Board::spacingY);
    // From another group onto an empty place: the place it leaves there stays empty too.
    checkProjection(drop(1,0,point(0,1)));
    assert(picture(group,n)==L"apqbc" && picture(other,n)==L"_r" && other[0].skip==1);
    // An insertion inside a group closes the place left. The empty place stays among the others.
    data.groups[0].tiles=tiles({L"a",L"b",L"c"});
    data.groups[0].tiles[1].skip=1;
    checkProjection(drop(0,0,point(0,3,.9f)));
    assert(picture(group,n)==L"_bca");
    // The title still sends a tile to the end of its group, which closes up.
    checkProjection(board().project(data,0,0,board().target({board().blocks[0].bounds.X+20,board().blocks[0].bounds.Y+20},false,0,0)));
    assert(picture(group,n)==L"_cab");

    // One more row under a full one, as long as nothing stands there.
    Layout rows;
    rows.groups={{L"G",tiles({L"a",L"b",L"c"})}};
    const Board full(rows.groups,3,1920,1040);
    const auto& r=full.blocks[0].bounds;
    const PointF under{r.X+1.5f*full.step,r.Y+56+1.5f*full.step};
    const auto lower=full.target(under,false,0,2);
    assert(lower.destination==0 && lower.vacant && lower.slot==4);
    checkProjection(full.project(rows,0,2,lower));
    assert(picture(rows.groups[0].tiles,3)==L"ab__c" && rows.groups[0].tiles[2].skip==2);
    assert(Board(rows.groups,3,1920,1040).blocks[0].bounds.Height==2*full.step+Board::headerStep-Board::spacingY);
    // With a group right below, that row is not free: the tile starts a group, as before.
    rows.groups={{L"G",tiles({L"a",L"b",L"c"})},{L"S",tiles({L"p",L"q",L"r"})}};
    const Board stacked(rows.groups,3,1920,1040);
    const auto& top=stacked.blocks[0].bounds;
    assert(stacked.blocks[1].bounds.X==top.X && stacked.blocks[1].bounds.Y>top.GetBottom());
    const auto between=stacked.target({top.X+1.5f*stacked.step,top.GetBottom()+6},false,0,2);
    assert(between.createGroup && !between.vacant);
    std::cout << "PASS empty places: stored rows, drop on a free place, insertion, origin, extra row and neighbours\n";
}

static std::vector<tis::Tile> folderTiles(int count) {
    std::vector<tis::Tile> tiles;
    for (int i=0;i<count;++i) {
        const auto id=L"t"+std::to_wstring(i);
        tiles.push_back({{id,id,{}},id,{}});
    }
    return tiles;
}
static std::vector<tis::Group> plainGroup(int count) {return {{L"",folderTiles(count)}};}
static void checkFolderGrid() {
    using tis::FolderGrid;
    using Gdiplus::PointF;
    for (const float height:{600.f,1040.f}) for (const int count:{2,3,7,30,120}) {
      for (const PointF& icon:{PointF{960,height/2},PointF{148,174},PointF{1840,80},PointF{148,height},PointF{1840,height}}) {
        const FolderGrid grid(plainGroup(count),tis::reorder::Board({},3,1920,height),icon);
        const auto& card=grid.card;
        // On screen, clear of the sidebar, and off centre only against an edge.
        assert(card.X>=58 && card.Y>=12 && card.GetRight()<=1908.5f && card.GetBottom()<=height-11.5f);
        assert(std::abs(card.X+card.Width/2-icon.X)<=1 || card.X==58 || card.GetRight()>1907);
        assert(std::abs(card.Y+card.Height/2-icon.Y)<=1 || card.Y==12 || card.GetBottom()>height-13);
        assert(card.Contains(grid.origin));
        for (int i=0;i<count;++i) {
            const auto r=grid.tile(i);
            assert(grid.card.Contains(r) && grid.at({r.X+3,r.Y+3})==i);
        }
      }
    }
}

// Neighbours give way in a row as in a group. Rows may stay partly filled.
static void checkFolderRows() {
    using namespace tis;
    for (const int across:{3,4,5}) for (int count=2;count<=across;++count) {
        Layout group;
        group.groups={{L"A",folderTiles(count)}};
        const reorder::Board board(group.groups,across,1920,1040);
        const FolderGrid grid(plainGroup(count),board,{900,500});
        assert(grid.board.blocks[0].lines==std::vector<int>{count} && grid.board.step==board.step);
        const auto first=board.tile(0,0),cell=grid.tile(0);
        for (int lifted=0;lifted<count;++lifted) for (int column=0;column<count*static_cast<int>(board.step)-5;column+=7) {
            const auto x=static_cast<float>(column);
            auto draft=group;
            board.project(draft,0,lifted,board.target({first.X+x,first.Y+60},false,0,lifted));
            Layout folder;
            folder.groups=grid.groups;
            grid.board.project(folder,0,lifted,grid.target({cell.X+x,cell.Y+60},false,0,lifted));
            assert(folder.groups.size()==1);
            for (int i=0;i<count;++i)
                assert(folder.groups[0].tiles[i].app.id==draft.groups[0].tiles[i].app.id && !folder.groups[0].tiles[i].newRow);
        }
    }
    const reorder::Board board({},3,1920,1040);
    const PointF icon{900,500};
    auto groups=plainGroup(5);
    // Letters name the tiles, bars separate the rows.
    const auto text=[&] {
        wstring all;
        const auto lines=FolderGrid(groups,board,icon).board.blocks[0].lines;
        for (int i=0;i<static_cast<int>(groups[0].tiles.size());++i) {
            if (i && !reorder::cell(lines,i).column) all+=L'|';
            all+=groups[0].tiles[i].app.id.back();
        }
        return all;
    };
    const auto drag=[&](int lifted,int row,float columns,float rows=0) {
        const FolderGrid grid(groups,board,icon);
        const FolderGrid still(groups,board,icon,&grid,{264,76});
        const auto first=still.tile(0),before=grid.tile(0);
        assert(std::abs(first.X-before.X)<=1 && std::abs(first.Y-before.Y)<=1); // Nothing jumps at the start.
        const PointF p{first.X+columns*still.board.step,first.Y+(static_cast<float>(row)+.5f+rows)*still.board.step};
        Layout draft;
        draft.groups=groups;
        still.board.project(draft,0,lifted,still.target(p,false,0,lifted));
        groups=std::move(draft.groups);
        assert(groups.size()==1);
        const FolderGrid result(groups,board,icon);
        for (const int length:result.board.blocks[0].lines) assert(length>0 && length<=3);
    };
    assert(text()==L"012|34");
    drag(0,1,2.5f);         assert(text()==L"12|340"); // The first row stays short.
    drag(4,1,1.5f,.5f);     assert(text()==L"12|34|0"); // Below the last row.
    drag(0,0,.5f,-.5f);     assert(text()==L"1|2|34|0"); // Above the first one.
    drag(2,1,.5f,.5f);      assert(text()==L"1|2|3|4|0"); // Between two rows.
    drag(4,0,1.5f);         assert(text()==L"10|2|3|4");
    drag(4,0,1.1f);         assert(text()==L"140|2|3");
    drag(3,0,.1f);          assert(text()==L"214|0|3"); // A full row pushes its last tile on.
    drag(4,2,.5f,.5f);      assert(text()==L"214|0|3"); // Alone in its row already.
    const FolderGrid grid(groups,board,icon);
    assert(grid.below(2)==3 && grid.below(3)==4 && grid.below(4)==4 && grid.above(4)==3 && grid.above(3)==0 && grid.above(0)==0);
    // More tiles per row: full rows flow on, chosen starts stay.
    const FolderGrid wide(groups,reorder::Board({},5,1920,1040),icon);
    assert(wide.board.blocks[0].lines==(std::vector<int>{4,1}));
    std::cout << "PASS folder rows, insertion rule, overflow and keyboard cells\n";
}

// Groups of a folder follow the menu: creation in free space, moves by title,
// and the same places once stored and opened again.
static void checkFolderGroups() {
    using namespace tis;
    const reorder::Board menu({},3,1920,1040);
    const PointF icon{900,500};
    Tile folder;
    folder.app.id=L"folder:1";
    folder.children=folderTiles(5);
    folder.children[2].newRow=true; // 01|234
    const auto drag=[&](int group,int index,const std::function<PointF(const FolderGrid&)>& where) {
        const FolderGrid grid(folderGroups(folder),menu,icon);
        const FolderGrid still(folderGroups(folder),menu,icon,&grid,{420,320});
        Layout draft;
        draft.groups=still.groups;
        if (!still.board.project(draft,group,index,still.target(where(still),index<0,group,index))) return false;
        const FolderGrid proposal(still,std::move(draft.groups));
        storeGroups(folder,proposal.ordered());
        // Reopening shows the groups where they were dropped, relative to each other.
        const FolderGrid opened(folderGroups(folder),menu,icon);
        const auto shown=proposal.ordered();
        assert(opened.groups.size()==shown.size());
        for (size_t i=0;i<shown.size();++i) for (size_t j=0;j<shown.size();++j) {
            const auto at=[&](const FolderGrid& g,const wstring& name) {
                for (size_t k=0;k<g.groups.size();++k) if (g.groups[k].name==name) return g.board.blocks[k].bounds;
                assert(false);
                return RectF{};
            };
            const auto a=at(proposal,shown[i].name),b=at(proposal,shown[j].name);
            const auto c=at(opened,shown[i].name),d=at(opened,shown[j].name);
            assert(std::abs(a.X-b.X-c.X+d.X)<1 && std::abs(a.Y-b.Y-c.Y+d.Y)<1);
        }
        return true;
    };
    const auto text=[&] {
        wstring all;
        for (const auto& group:folderGroups(folder)) {
            all+=L"["+group.name+L":";
            for (const auto& tile:group.tiles) all+=(tile.newRow?L"|":L"")+tile.app.id.substr(1);
            all+=L']';
        }
        return all;
    };
    const auto beside=[](const FolderGrid& g) {
        const auto r=g.board.blocks[0].bounds;
        return PointF{r.GetRight()+g.shift.X+90,r.Y+g.shift.Y+90};
    };
    const auto under=[](const FolderGrid& g) {
        const auto r=g.board.blocks[0].bounds;
        return PointF{r.X+g.shift.X+40,r.GetBottom()+g.shift.Y+100};
    };
    assert(text()==L"[:01|234]");
    bool done=drag(0,0,beside);
    assert(done && text()==L"[:1|234][New group:0]");
    done=drag(0,3,under);
    assert(done && folder.sections.size()==3 && folder.children.size()==5);
    // Joining a group through its title, which becomes its last tile.
    int target=0;
    const auto title=[&target](const FolderGrid& g) {const auto r=g.heading(target);return PointF{r.X+30,r.Y+20};};
    int source=-1;
    const auto find=[&](const wstring& id) {
        const auto all=folderGroups(folder);
        for (int g=0;g<static_cast<int>(all.size());++g) for (int i=0;i<static_cast<int>(all[g].tiles.size());++i)
            if (all[g].tiles[i].app.id==id) return std::pair{g,i};
        return std::pair{-1,-1};
    };
    source=find(L"t4").first;
    target=find(L"t0").first;
    done=drag(source,0,title);
    assert(done && folder.sections.size()==2 && find(L"t4").first==find(L"t0").first && find(L"t4").second==1);
    // Moving a whole group by its title. The tiles stay together.
    source=find(L"t0").first;
    done=drag(source,-1,[&](const FolderGrid& g) {
        const auto r=g.board.blocks[1-source].bounds;
        return PointF{r.X+g.shift.X+25,r.GetBottom()+g.shift.Y+40};
    });
    assert(done && text()==L"[:1|23][New group:04]");
    const auto placed=FolderGrid(folderGroups(folder),menu,icon);
    assert(placed.board.blocks[1].bounds.Y>placed.board.blocks[0].bounds.Y);
    // The last tile leaves a group, and the group disappears.
    done=drag(1,1,[](const FolderGrid& g) {const auto r=g.tile(0,0);return PointF{r.X+4,r.Y+r.Height/2};});
    assert(done && text()==L"[:41|23][New group:0]");
    done=drag(1,0,[](const FolderGrid& g) {const auto r=g.tile(0,0);return PointF{r.X+4,r.Y+r.Height/2};});
    assert(done && folder.sections.empty() && text()==L"[:04123]");
    // Crowded folders stay on screen, with every group apart.
    std::vector<Group> many;
    for (int i=0;i<14;++i) {
        many.push_back({L"G"+to_wstring(i),{}});
        for (int j=0;j<=i%7;++j) {const auto id=L"g"+to_wstring(i)+L"."+to_wstring(j);many.back().tiles.push_back({{id,id,{}},{},{}});}
    }
    for (const auto& size:{SizeF{1920,1040},SizeF{1280,680},SizeF{1000,560}}) {
        const FolderGrid grid(many,reorder::Board({},4,size.Width,size.Height),{200,200});
        assert(grid.card.X>=58 && grid.card.Y>=12 && grid.card.GetRight()<=size.Width-11.5f && grid.card.GetBottom()<=size.Height-11.5f);
        for (size_t i=0;i<many.size();++i) for (size_t j=0;j<i;++j)
            assert(!grid.board.blocks[i].bounds.IntersectsWith(grid.board.blocks[j].bounds));
    }
    std::cout << "PASS folder groups: creation, joining, moves by title, removal, reopening and crowded cards\n";
}

// A chosen image replaces the miniatures. The zoom applies to both.
// The points of a part of a picture that pass the test.
template<class Test> static int points(Gdiplus::Bitmap& bitmap,const Gdiplus::Rect& part,Test test) {
    int found=0;
    for (int y=part.Y;y<part.GetBottom();++y) for (int x=part.X;x<part.GetRight();++x) {
        Gdiplus::Color pixel;
        assert(bitmap.GetPixel(x,y,&pixel)==Gdiplus::Ok);
        if (test(pixel)) ++found;
    }
    return found;
}
static void checkFolderIcon() {
    using namespace tis;
    const auto solid=[](unsigned color) {
        auto image=std::make_shared<Bitmap>(64,64,PixelFormat32bppPARGB);
        Graphics g(image.get());
        g.Clear(Color(0xff000000|color));
        return image;
    };
    Tile folder;
    folder.app.id=L"folder:1";
    folder.children={Tile{{L"c0",L"c0",{}},{},{}},Tile{{L"c1",L"c1",{}},{},{}}};
    images[key(folder.children[0])]=images[key(folder.children[1])]=solid(0xff0000);
    const auto count=[&](unsigned color) {
        Bitmap bitmap(124,124,PixelFormat32bppPARGB);
        {Graphics g(&bitmap);paintTile(g,folder,RectF(0,0,124,124),false);}
        return points(bitmap,{0,0,124,124},[color](const Color& pixel) {return (pixel.GetValue()&0xffffffu)==color;});
    };
    folder.scale=100; // Explicit: the comparison must not depend on the default zoom.
    const int normal=count(0xff0000);
    folder.scale=50;
    const int reduced=count(0xff0000);
    assert(normal>1500 && reduced>200 && reduced<normal/2);
    folder.scale=0;
    folder.image=L"image";
    assert(count(0xff0000)==0); // Still loading.
    images[key(folder)]=solid(0x00ff00);
    assert(count(0x00ff00)>3000 && count(0xff0000)==0);
    images[key(folder)]={};
    assert(count(0xff0000)>800); // An unreadable file falls back to the contents.
    assert(TileTip::text(Appearance{},folder).empty());
    folder.title=L"Tools";
    assert(TileTip::text(Appearance{},folder)==L"Tools");
    images.clear();
    miniatures.clear();
    std::cout << "PASS folder image, miniatures, zoom, fallback and tooltip\n";
}

// The open card uses its own fill, then the general one, then the menu tint.
static void checkFolderFill() {
    using namespace tis;
    const auto previous=layout;
    layout={};
    Tile folder;
    folder.app.id=L"folder:1";
    folder.children={Tile{{L"c0",L"c0",{}},{},{}},Tile{{L"c1",L"c1",{}},{},{}}};
    layout.groups.push_back({L"Test",{folder}});
    auto& tile=layout.groups[0].tiles[0];
    folderView=std::make_unique<FolderView>(FolderView{tile.app.id,folderGrid(tile)});
    const auto fill=[] {
        Bitmap bitmap(32,32,PixelFormat32bppARGB);
        {
            Graphics g(&bitmap);
            g.TranslateTransform(-folderView->grid.card.X,-folderView->grid.card.Y);
            drawCard(g);
        }
        Color pixel;
        assert(bitmap.GetPixel(8,8,&pixel)==Ok);
        return pixel.GetValue();
    };
    layout.style.tint=0x0000ff; layout.style.shade=100;
    assert(fill()==0xff0000ff);
    layout.style.folderColor=0x00ff00; layout.style.folderOpacity=100;
    assert(fill()==0xff00ff00);
    tile.folderColor=0xff0000; tile.folderOpacity=100;
    assert(fill()==0xffff0000);
    tile.folderOpacity=20;
    assert((fill()>>24u)==51u);
    auto edited=tile;
    edited.folderColor=0xffffff; edited.folderOpacity=100;
    tilePreview=TilePreview{edited,{}};
    assert(fill()==0xffffffff); // Live preview.
    tilePreview.reset();
    folderView.reset();
    layout=previous;
    images.clear();
    std::cout << "PASS open folder fill, general setting, menu tint and preview\n";
}

// Real mouse and keyboard messages on a hidden window, with a temporary store.
static void checkFolderGestures() {
    using namespace tis;
    const auto oldLayout=layout;
    const auto oldStore=storeFile;
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"TileinStart.FolderTest";
    checkProjection(RegisterClassW(&wc)!=0);
    hwnd=CreateWindowExW(0,wc.lpszClassName,L"",WS_POPUP,0,0,1920,1040,nullptr,nullptr,wc.hInstance,nullptr);
    checkProjection(hwnd!=nullptr);
    storeFile=fs::temp_directory_path()/(L"tis-folder-"+to_wstring(GetCurrentProcessId())+L".json");
    width=1920;height=1040;dpi=1;offset=0;fade.open=true;fade.phase=1;
    layout=Layout{};
    layout.initialized=true;
    layout.groups={{L"A",{}},{L"B",{},true}};
    for (const auto name:{L"a0",L"a1",L"a2",L"a3"}) layout.add(0,{name,name,{}});
    layout.add(1,{L"b0",L"b0",{}});
    const auto send=[](UINT message,const PointF& p) {
        SendMessageW(hwnd,message,0,MAKELPARAM(static_cast<int>(p.X),static_cast<int>(p.Y)));
    };
    const auto settle=[] {
        const auto start=Clock::now();
        while (millis(start)<2000 && (gesture || (folderView && (folderView->ticking || !folderView->open)))) {
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
            Sleep(5);
        }
        assert(!gesture);
    };
    const auto center=[](int g,int i) {
        arrangeHits();
        const auto h=std::find(hits.begin(),hits.end(),Hit{TileHit,g,i});
        checkProjection(h!=hits.end());
        return PointF{h->rect.X+h->rect.Width/2,h->rect.Y+h->rect.Height/2};
    };
    const auto drag=[&](const PointF& from,const PointF& to) {
        send(WM_LBUTTONDOWN,from);
        send(WM_MOUSEMOVE,{from.X+9,from.Y});
        send(WM_MOUSEMOVE,to);
    };
    const auto cell=[](int i) {
        const auto r=folderView->grid.tile(i);
        return PointF{r.X+r.Width/2,r.Y+r.Height/2};
    };
    auto to=center(0,2);
    // A widget makes no folder, whether it is dropped or receives the other.
    for (const int widget:{0,2}) {
        auto& id=layout.groups[0].tiles[widget].app.id;
        const auto own=std::exchange(id,L"widget:Forecast");
        drag(center(0,0),to);
        assert(gesture->valid && gesture->target.onto<0);
        SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
        settle();
        id=own;
    }
    // The border of a tile still reorders, its middle makes a folder.
    drag(center(0,0),{to.X+50,to.Y});
    assert(gesture->target.onto<0);
    send(WM_MOUSEMOVE,to);
    assert(gesture->target.onto==2 && layout.groups[0].tiles.size()==4);
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    settle();
    assert(layout.groups[0].tiles.size()==4 && !fs::exists(storeFile));
    drag(center(0,0),to);
    send(WM_LBUTTONUP,to);
    settle();
    assert(layout.groups[0].tiles.size()==3 && layout.groups[0].tiles[1].children.size()==2);
    // Add the only tile of another group. That group disappears.
    to=center(0,1);
    drag(center(1,0),to);
    send(WM_LBUTTONUP,to);
    settle();
    assert(layout.groups.size()==1 && layout.groups[0].tiles[1].children.size()==3);
    assert(Layout::load(storeFile).groups[0].tiles[1].children[2].app.id==L"b0");
    // Click to open, click elsewhere to close.
    const auto click=[&](const PointF& p) {send(WM_LBUTTONDOWN,p);send(WM_LBUTTONUP,p);};
    click(center(0,1));
    assert(folderOpen() && folderView->phase<1);
    settle();
    assert(folderOpen() && folderView->phase==1);
    click({folderView->grid.card.X-30,folderView->grid.card.Y});
    assert(folderView && !folderOpen());
    settle();
    assert(!folderView && fade.open);
    click(center(0,1));
    settle();
    // Move the first tile to the end of the folder, then cancel another move.
    drag(cell(0),cell(2));
    send(WM_LBUTTONUP,cell(2));
    settle();
    const auto ids=[] {
        wstring all;
        for (const auto& t:layout.groups[0].tiles[1].children) all+=t.app.id;
        return all;
    };
    assert(ids()==L"a0b0a2");
    drag(cell(0),cell(1));
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    assert(folderOpen());
    settle();
    assert(ids()==L"a0b0a2");
    // Drop below the only row, cancel at the same place, then restore the row.
    const auto rows=[] {return layout.groups[0].tiles[1].children;};
    const auto below=[&](int i) {
        const auto p=cell(i);
        return PointF{p.X,p.Y+folderView->grid.board.step*.6f};
    };
    auto spot=below(0);
    drag(cell(2),spot);
    assert(folderView->grid.board.blocks[0].lines==(std::vector<int>{2,1}) && !rows()[2].newRow);
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    settle();
    assert(folderView->grid.board.blocks[0].lines==std::vector<int>{3} && !rows()[2].newRow && GetCapture()!=hwnd);
    spot=below(0);
    drag(cell(2),spot);
    send(WM_LBUTTONUP,spot);
    settle();
    assert(ids()==L"a0b0a2" && folderView->grid.board.blocks[0].lines==(std::vector<int>{2,1}));
    assert(Layout::load(storeFile).groups[0].tiles[1].children[2].newRow);
    focusChild(1);
    SendMessageW(hwnd,WM_KEYDOWN,VK_DOWN,0);
    assert(focus.child==2);
    SendMessageW(hwnd,WM_KEYDOWN,VK_UP,0);
    assert(focus.child==0);
    spot=cell(1);
    spot.X+=folderView->grid.board.step;
    drag(cell(2),spot);
    send(WM_LBUTTONUP,spot);
    settle();
    assert(ids()==L"a0b0a2" && folderView->grid.board.blocks[0].lines==std::vector<int>{3} && !rows()[2].newRow);
    // Free space inside the card makes a group, as in the menu.
    spot=cell(1);
    spot.X+=folderView->grid.board.step*2.4f;
    drag(cell(2),spot);
    assert(folderView->grid.groups.size()==2 && rows().size()==3);
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    settle();
    assert(folderOpen() && folderView->grid.groups.size()==1);
    spot=cell(2);
    spot.X+=folderView->grid.board.step*1.4f;
    drag(cell(2),spot);
    send(WM_LBUTTONUP,spot);
    settle();
    const auto saved=[] {return Layout::load(storeFile).groups[0].tiles[1].sections;};
    assert(folderOpen() && saved().size()==2 && saved()[1].name==L"New group" && saved()[1].count==1);
    // Its title renames it in place, then moves it.
    const auto heading=[] {const auto r=folderView->grid.heading(1);return PointF{r.X+20,r.Y+20};};
    click(heading());
    assert(editing && editing->folder==folderView->id && editing->group==1);
    SetWindowTextW(editing->field,L"Games");
    finishTitle(EndEdit::Accept);
    assert(!editing && folderOpen() && saved()[1].name==L"Games" && folderView->grid.groups[1].name==L"Games");
    // Neither group needs a title. Nothing shows in its place under the mouse, but the keyboard is seen there.
    const auto retitle=[&](PCWSTR title) {
        click(heading());
        assert(editing && editing->text()==groupTitle(saved()[1].name));
        SetWindowTextW(editing->field,title);
        finishTitle(EndEdit::Accept);
        assert(!editing && folderOpen() && saved().size()==2 && groupTitle(saved()[1].name)==title);
    };
    const auto shown=[&] {
        Bitmap frame(static_cast<int>(width),static_cast<int>(height),PixelFormat32bppPARGB);
        {Graphics g(&frame);draw(g);}
        vector<ARGB> pixels;
        Color c;
        const int left=static_cast<int>(heading().X)-20,middle=static_cast<int>(heading().Y)+5;
        for (int x=0;x<90;++x) {
            assert(frame.GetPixel(left+x,middle,&c)==Ok);
            pixels.push_back(c.GetValue());
        }
        return pixels;
    };
    const auto one=[](const vector<ARGB>& pixels) {return std::count(pixels.begin(),pixels.end(),pixels.front())==static_cast<std::ptrdiff_t>(pixels.size());};
    hover=focus={};
    assert(!one(shown()));
    retitle(L"");
    hover=focus={};
    const auto bare=shown();
    hover=folderHit(Heading,1);
    assert(untitled(saved()[0].name) && untitled(saved()[1].name) && one(bare) && shown()==bare);
    hover={};
    focus=folderHit(Heading,1);
    assert(shown()!=bare);
    focus={};
    retitle(L"Games");
    spot=folderView->grid.heading(0).X>0?PointF{folderView->grid.heading(0).X+20,cell(0).Y+folderView->grid.board.step+30}:PointF{};
    drag(heading(),spot);
    assert(folderView->lifted && folderView->sourceIndex<0);
    send(WM_LBUTTONUP,spot);
    settle();
    assert(saved()[1].name==L"Games" && folderView->grid.heading(1).Y>folderView->grid.heading(0).Y+100);
    // Joining the other row makes a single group again.
    spot=cell(1);
    spot.X+=folderView->grid.board.step;
    drag(cell(2),spot);
    send(WM_LBUTTONUP,spot);
    settle();
    assert(saved().empty() && ids()==L"a0b0a2" && folderView->grid.groups.size()==1);
    // Drag outside and cancel, then drop beside the grid tiles.
    const PointF first=cell(0);
    drag(first,{folderView->grid.card.X-40,900});
    assert(dragging && beforeTaking && !folderOpen());
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    settle();
    assert(!dragging && !beforeTaking && ids()==L"a0b0a2");
    dropFolder();
    click(center(0,1));
    settle();
    drag(cell(0),{folderView->grid.card.X-40,900});
    to=center(0,0);
    send(WM_MOUSEMOVE,{to.X-50,to.Y});
    send(WM_LBUTTONUP,{to.X-50,to.Y});
    settle();
    assert(layout.groups.size()==1 && layout.groups[0].tiles.size()==4);
    assert(layout.groups[0].tiles[0].app.id==L"a0" && layout.groups[0].tiles[2].children.size()==2);
    // Escape closes the folder, then keyboard focus walks inside it.
    dropFolder();
    openFolder(layout.groups[0].tiles[2].app.id);
    settle();
    SendMessageW(hwnd,WM_KEYDOWN,VK_RIGHT,0);
    SendMessageW(hwnd,WM_KEYDOWN,VK_RIGHT,0);
    assert(focus.child==1 && tileOf(focus).app.id==L"a2");
    SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    settle();
    assert(!folderView && fade.open && focus.kind==Nothing);
    // Deleting inside leaves one tile, so the folder closes and collapses.
    openFolder(layout.groups[0].tiles[2].app.id);
    settle();
    focusChild(0);
    SendMessageW(hwnd,WM_KEYDOWN,VK_DELETE,0);
    assert(!folderView && !layout.groups[0].tiles[2].folder() && layout.groups[0].tiles[2].app.id==L"a2");
    // Dropped one place after itself, the last tile stays there and the file keeps the empty place.
    layout.groups={{L"A",{}}};
    for (const auto name:{L"a0",L"a1"}) layout.add(0,{name,name,{}});
    {
        const auto from=center(0,1);
        const PointF free{from.X+boardOf(layout.groups).step,from.Y};
        // Held off-centre, the lifted tile leaves a corner of that place in view.
        const PointF held{free.X+40,free.Y+40};
        drag(from,held);
        assert(gesture && gesture->target.vacant && gesture->target.slot==2);
        // Nothing else moves towards an empty place, so the place itself is marked.
        const auto corner=[&] {
            Bitmap frame(static_cast<int>(width),static_cast<int>(height),PixelFormat32bppPARGB);
            {Graphics g(&frame);draw(g);}
            Color c;
            assert(frame.GetPixel(static_cast<int>(free.X-50),static_cast<int>(free.Y-50),&c)==Ok);
            return c.GetValue();
        };
        const auto marked=corner();
        gesture->target.vacant=false;
        const auto plain=corner();
        gesture->target.vacant=true;
        assert(marked!=plain);
        send(WM_LBUTTONUP,held);
        settle();
        assert(layout.groups[0].tiles[1].app.id==L"a1" && layout.groups[0].tiles[1].skip==1);
        assert(Layout::load(storeFile).groups[0].tiles[1].skip==1);
    }
    // A mouse move can come between the removal of a tile and the next paint. The hit list
    // must already follow the layout: it used to name the removed tile, which stopped the program.
    layout.groups={{L"A",{}}};
    for (const auto name:{L"a0",L"a1"}) layout.add(0,{name,name,{}});
    const auto removed=center(0,1);
    focus=*std::find(hits.begin(),hits.end(),Hit{TileHit,0,1});
    SendMessageW(hwnd,WM_KEYDOWN,VK_DELETE,0);
    assert(layout.groups[0].tiles.size()==1);
    send(WM_MOUSEMOVE,removed);
    assert(hover.kind!=TileHit);
    if (iconThread.joinable()) iconThread.join();
    decoded.clear();
    fs::remove(storeFile);
    storeFile=oldStore;
    fade=MenuFade{};
    hover=focus=pressed={};
    layout=oldLayout;
    SetWindowLongPtrW(hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(DefWindowProcW));
    DestroyWindow(hwnd);
    hwnd=nullptr;
    images.clear();
    std::cout << "PASS folder drop, open, close, inner reorder, rows, groups, renaming, extraction, cancellation, keyboard, a drop on an empty place and a move after a removal\n";
}

static void checkMenuFade() {
    using tis::MenuFade;
    MenuFade transition;
    assert(transition.complete() && transition.alpha()==0);
    transition.open=true;
    transition.advance(MenuFade::inMs/2);
    const auto mid=transition.alpha();
    assert(mid==128 && !transition.complete());
    transition.open=false;
    assert(transition.alpha()==mid);
    transition.advance(MenuFade::outMs/4);
    assert(transition.alpha()>0 && transition.alpha()<mid);
    transition.open=true;
    transition.advance(MenuFade::inMs);
    assert(transition.complete() && transition.alpha()==255);
    transition.open=false;
    transition.advance(MenuFade::outMs);
    assert(transition.complete() && transition.alpha()==0);
    // What each animation makes of the same instant: a fade never moves the menu, a slide never
    // makes it translucent, and the way to go shrinks at each step until the menu is in place.
    using tis::Animation;
    MenuFade coming;
    coming.open=true;
    assert(coming.alpha(Animation::Slide)==0 && coming.alpha(Animation::FadeAndSlide)==0);
    int left=41;
    for (int step=0;step<10;++step) {
        coming.advance(MenuFade::inMs/10);
        const int way=coming.offset(Animation::Slide,40);
        assert(coming.offset(Animation::Fade,40)==0 && way==coming.offset(Animation::FadeAndSlide,40) && way>=0 && way<left);
        assert(coming.alpha(Animation::Slide)==255 && coming.alpha(Animation::Fade)==coming.alpha() &&
               coming.alpha(Animation::FadeAndSlide)==coming.alpha());
        left=way;
    }
    coming.advance(1); // Ten tenths of the time may fall a hair short of the whole.
    assert(coming.complete() && left==0 && coming.offset(Animation::Slide,40)==0);
    coming.open=false;
    coming.advance(MenuFade::outMs);
    assert(coming.complete() && coming.alpha(Animation::Slide)==0 && coming.offset(Animation::Slide,40)==40);
    // The menu comes from the side of the taskbar: where the work area is short of the screen.
    const auto side=[](LONG left,LONG top,LONG right,LONG bottom) {
        const auto step=tis::taskbarSide({0,0,1920,1080},{left,top,right,bottom});
        return std::pair(step.x,step.y);
    };
    assert(side(0,0,1920,1040)==std::pair(0L,1L) && side(0,40,1920,1080)==std::pair(0L,-1L));
    assert(side(60,0,1920,1080)==std::pair(-1L,0L) && side(0,0,1860,1080)==std::pair(1L,0L) && side(0,0,1920,1080)==std::pair(0L,1L));
    std::cout << "PASS menu animation: fade endpoints, mid-animation reversal, slide, side of the taskbar\n";
}

// Where a menu that does not fill the screen stands, which sides can be pulled, and how far.
static void checkMenuPlace() {
    using namespace tis;
    const auto same=[](const RECT& a,const RECT& b) {return EqualRect(&a,&b)!=FALSE;};
    constexpr RECT work{0,0,1920,1040},button{600,1040,648,1080},unknown{};
    constexpr SIZE size{800,600};
    constexpr POINT below{0,1};
    Appearance a;
    assert(same(placed(work,size,a,below,button),work) && sideAt({1919,0},work,a)==HTCLIENT);
    a.fullScreen=false;
    const auto menu=placed(work,size,a,below,button);
    assert(same(menu,{600,440,1400,1040}));
    assert(same(placed(work,size,a,below,unknown),{0,440,800,1040}));
    // Against the button even when there is less room than its width on its right.
    assert(same(placed(work,size,a,below,{1300,1040,1348,1080}),{1300,440,1920,1040}));
    assert(same(placed(work,size,a,below,{1800,1040,1848,1080}),{1620,440,1920,1040}));
    assert(same(placed({60,0,1920,1080},size,a,{-1,0},{0,0,60,48}),{60,480,860,1080}));
    assert(same(placed({0,0,1860,1080},size,a,{1,0},{1860,0,1920,48}),{1060,480,1860,1080}));
    // The sides that hold it do not move. A corner reaches twice as far as a side.
    const auto side=[&](LONG x,LONG y) {return sideAt({x,y},menu,a);};
    assert(side(1000,700)==HTCLIENT && side(600,700)==HTCLIENT && side(1000,1039)==HTCLIENT && side(600,1039)==HTCLIENT);
    assert(side(1399,700)==HTRIGHT && side(1393,700)==HTCLIENT && side(1000,440)==HTTOP && side(1000,446)==HTCLIENT);
    assert(side(1399,440)==HTTOPRIGHT && side(1390,440)==HTTOPRIGHT && side(1399,450)==HTTOPRIGHT && side(600,440)==HTTOP);
    assert(side(1400,700)==HTCLIENT);
    const auto pulled=[&](WPARAM held,LONG x,LONG y) {return pulledTo(menu,held,{x,y},work,a);};
    assert(same(pulled(HTTOPRIGHT,-100,50),{600,490,1300,1040}) && same(pulled(HTTOP,-100,50),{600,490,1400,1040}));
    assert(same(pulled(HTTOPRIGHT,5000,-5000),{600,0,1920,1040}) && same(pulled(HTTOPRIGHT,-5000,5000),{600,944,696,1040}));
    // Both sides of a centred menu move alike.
    a.across=Across::Center;
    a.down=Down::Center;
    const auto centred=placed(work,size,a,below,button);
    assert(same(centred,{560,220,1360,820}) && sideAt({560,220},centred,a)==HTTOPLEFT && sideAt({1359,819},centred,a)==HTBOTTOMRIGHT);
    assert(same(pulledTo(centred,HTRIGHT,{40,0},work,a),{520,220,1400,820}) && same(pulledTo(centred,HTTOPLEFT,{40,-20},work,a),{600,200,1320,840}));
    assert(same(pulledTo(centred,HTBOTTOMLEFT,{-5000,5000},work,a),work));
    a.across=Across::Right;
    a.down=Down::Top;
    const auto other=placed(work,size,a,below,button);
    assert(same(other,{1120,0,1920,600}) && sideAt({1120,599},other,a)==HTBOTTOMLEFT && sideAt({1919,0},other,a)==HTCLIENT);
    assert(same(placed(work,{4000,4000},a,below,button),work));
    // A menu that slides toward the taskbar is only cut where it would cover it.
    workArea=work;
    for (const auto& [home,seen]:{std::pair(menu,RECT{0,0,800,590}),std::pair(other,RECT{0,0,800,600}),std::pair(work,RECT{0,0,1920,1030})}) {
        menuHome=home;
        assert(same(uncovered(10),seen));
    }
    workArea=menuHome={};
    std::cout << "PASS menu that does not fill the screen: places, sides to pull, limits\n";
}
static bool lit(const Gdiplus::Color& pixel) {return pixel.GetRed()>160;}
static void checkTileLabels() {
    using namespace tis;
    Appearance style;
    Tile tile;
    tile.app.name=L"Application & tools";
    tile.title=L"Label";
    tile.color=0;
    tile.opacity=100;
    for (auto global:{Always,Never}) for (auto local:{UseGlobal,Always,Never}) {
        style.labels=global;
        tile.labels=local;
        const bool expected=local==Always || (local==UseGlobal && global==Always);
        const auto tip=TileTip::text(style,tile);
        assert(expected?tip.empty():tip==tile.app.name);
        for (bool hot:{false,true}) {
            Bitmap bitmap(124,124,PixelFormat32bppPARGB);
            {
                Graphics g(&bitmap);
                drawTile(g,style,tile,{},RectF(0,0,124,124),hot);
            }
            // Sample only the caption area, excluding the hover border.
            const int bright=points(bitmap,{6,102,109,19},lit);
            assert(expected?bright>10:bright==0);
        }
    }
    tile.title.clear();
    tile.labels=Always;
    assert(TileTip::text(style,tile)==tile.app.name);
    // Keep the caption's bottom line fixed and wrap upward, including a
    // single word wider than the tile. No icon pixels in this fixture.
    tile.app.name.clear();
    for (const auto* caption:{L"Short",L"Table of the characters",L"OneVeryLongApplicationWithNoSpaces"}) {
        tile.title=caption;
        Bitmap bitmap(124,124,PixelFormat32bppPARGB);
        {
            Graphics g(&bitmap);
            drawTile(g,style,tile,{},RectF(0,0,124,124));
        }
        const int upper=points(bitmap,{4,66,116,37},lit),lower=points(bitmap,{4,103,116,21},lit);
        assert(lower>10 && (tile.title==L"Short"?upper==0:upper>10));
    }
    std::cout << "PASS short and wrapped tile captions, including long words\n";
    std::cout << "PASS label visibility and application name tooltip for hidden and empty captions\n";
}

// The tile of an application, black and without a caption, with a red icon in its middle.
static tis::Tile blackTile(PCWSTR id,int mode=tis::UseGlobal) {
    tis::Tile tile;
    tile.app={id,id,{}};
    tile.notifications=mode;
    tile.color=0;
    tile.opacity=100;
    return tile;
}
// How many points of a part of that tile pass a test, once it spans that many places.
template<class Test> static int noticedPoints(tis::Span size,const tis::Notice& notice,const Gdiplus::Rect& part,Test test) {
    const auto icon=std::make_shared<Gdiplus::Bitmap>(32,32,PixelFormat32bppPARGB);
    Gdiplus::Graphics(icon.get()).Clear(Gdiplus::Color(0xffff0000));
    tis::Appearance style;
    style.labels=tis::Never;
    const int w=size.across*128-4,h=size.down*128-4;
    Gdiplus::Bitmap bitmap(w,h,PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(&bitmap);
        drawTile(g,style,blackTile(L"A"),icon,Gdiplus::RectF(0,0,static_cast<float>(w),static_cast<float>(h)),false,false,size,tis::TilePart::Whole,notice);
    }
    return points(bitmap,part,test);
}
static bool isRed(const Gdiplus::Color& pixel) {return pixel.GetRed()>200 && pixel.GetGreen()<40;}
static bool isWhite(const Gdiplus::Color& pixel) {return pixel.GetRed()>160 && pixel.GetGreen()>160;}

// Which tile a notification belongs to, then what the tile makes of it: a number and the last
// message on the tile, the last three in the tooltip.
static void checkNotifications() {
    using namespace tis;
    using notifications::Sender;
    const vector<notifications::Entry> entries{
        {L"Mail!App",L"Mail",{}},{L"308046B0AF4A39CB",L"Firefox",L"C:\\Programs\\Firefox\\firefox.exe"},
        {L"Private",L"Private browsing",L"C:\\Programs\\Firefox\\private_browsing.exe"},
        {L"Edge",L"Microsoft Edge",L"C:\\Programs\\Edge\\msedge.exe"},{L"Other",L"Mail",L"C:\\Programs\\Other\\mail.exe"}};
    const auto owner=[&](const Sender& sender) {
        wstring all;
        for (const auto& id:owners(sender,entries)) all+=id+L" ";
        return all;
    };
    assert(owner({L"mail!app",L"Other name",{},{}})==L"Mail!App "); // Its identifier alone, although another one has its name.
    assert(owner({L"MSEdge",L"Edge",L"c:\\programs\\edge\\MSEDGE.EXE",{}})==L"Edge ");
    assert(owner({L"FirefoxToast-308046B0AF4A39CB",L"Firefox Nightly",L"C:\\Programs\\Firefox\\notifier.dll",{}})==L"308046B0AF4A39CB ");
    assert(owner({L"FirefoxToast-Other",L"Another",L"C:\\Programs\\Firefox\\notifier.dll",{}}).empty());
    assert(owner({L"Unknown",L"mail",{},{}})==L"Mail!App Other " && owner({L"Unknown",{},{},{}}).empty());
    // A browser with a profile of its own, then a player that Windows 10 names by the file of its program.
    assert(owner({L"edge.UserData.Profile1",{},{},{}})==L"Edge " && owner({L"Edges.UserData",{},{},{}}).empty());
    assert(owner({L"Firefox.exe",{},L"Firefox.exe",{}})==L"308046B0AF4A39CB " && owner({L"fox.exe",{},L"fox.exe",{}}).empty());

    const auto message=[](unsigned id,long long time,PCWSTR title,PCWSTR body) {return notifications::Message{id,time,title,body};};
    layout={};
    layout.groups.push_back({L"Group",{blackTile(L"A"),blackTile(L"B",CountNotifications),blackTile(L"C")}});
    auto& tiles=layout.groups[0].tiles;
    tiles[2].children={blackTile(L"D",ReadNotifications),blackTile(L"E"),blackTile(L"F",NoNotifications)};
    received.accent=0x0078d4;
    received.senders={{L"A",L"A",{},{message(1,10,L"First",L"one"),message(4,40,L"Fourth",L""),message(2,20,L"Second",L"two"),message(3,30,L"Third",L"three")}},
        {L"b",L"B",{},{message(5,50,L"Text",L"text")}},{L"D",L"D",{},{message(6,60,L"D",L"d"),message(7,70,L"D",L"d")}},
        {L"E",L"E",{},{message(8,80,L"E",L"e")}},{L"F",L"F",{},{message(9,90,L"F",L"f")}}};
    sortNotifications();
    int wanted=wantedNotifications();
    auto none=noticeOf(tiles[0]),one=noticeOf(tiles[1]),folder=noticeOf(tiles[2]);
    assert(wanted==ReadNotifications && !none.count && one.count==1 && one.latest.empty());
    assert(folder.count==2 && folder.latest.empty()); // The general setting hides E, its own hides F.
    layout.style.notifications=ReadNotifications;
    const auto four=noticeOf(tiles[0]);
    folder=noticeOf(tiles[2]);
    assert(four.count==4 && four.latest.size()==3 && four.latest[0].id==4 && four.latest[2].id==2 && folder.count==3);
    layout.style.labels=Always;
    tiles[0].title=L"Label";
    assert(TileTip::text(layout.style,tiles[0],four)==L"A, 4 notifications\nFourth\nThird – three\nSecond – two");
    assert(TileTip::text(layout.style,tiles[1],one)==L"B, 1 notification" && TileTip::text(layout.style,tiles[0]).empty());
    auto lengthy=four;
    lengthy.latest={message(1,1,L"",wstring(500,L'x').c_str())};
    assert(TileTip::text(layout.style,tiles[0],lengthy)==L"A, 4 notifications\n"+wstring(159,L'x')+L"…");
    // Nothing is kept once no tile wants any.
    layout.style.notifications=NoNotifications;
    tiles={blackTile(L"A")};
    wanted=wantedNotifications();
    readNotifications();
    assert(!wanted && messages.empty() && received.senders.empty());

    const auto count=[](int across,const Notice& notice,const Rect& part,auto test) {return noticedPoints({across,1},notice,part,test);};
    const auto plate=[](const Color& pixel) {return (pixel.GetValue()&0xffffffu)==0x0078d4;};
    const Rect corner(90,4,34,26),whole(0,0,124,124);
    assert(count(1,{},whole,plate)==0 && count(1,four,corner,plate)>150);
    assert(count(1,four,corner,plate)==count(1,four,whole,plate) && count(1,four,corner,isWhite)>5);
    // The disc widens with the number, up to 99+.
    auto more=four;
    int widest=count(1,more,whole,plate);
    for (const int number:{40,400}) {
        more.count=number;
        const int wider=count(1,more,whole,plate);
        assert(wider>widest);
        widest=wider;
    }
    more.count=4000;
    assert(count(1,more,whole,plate)==widest);
    // One place wide, the icon stays in the middle and no message shows. Wider, the message takes
    // the top and the icon goes to the bottom left. Without its text the tile stays as it is.
    auto number=four;
    number.latest.clear();
    const Rect top(4,4,200,60),bottomLeft(4,84,40,36),middle(110,46,32,32);
    assert(count(1,four,{4,4,84,26},isWhite)==0 && count(1,four,{50,50,24,24},isRed)==24*24);
    assert(count(2,four,top,isWhite)>60 && count(2,four,bottomLeft,isRed)>500 && count(2,four,middle,isRed)==0);
    assert(count(2,number,top,isWhite)==0 && count(2,number,bottomLeft,isRed)==0 && count(2,number,middle,isRed)==32*32);
    layout={};
    std::cout << "PASS notifications: owner of each, order, folders, general and own settings, tooltip, number and message on the tile\n";
}

// Which tile a player belongs to, then what the tile makes of its track: the cover in place of the
// icon, the words and the two buttons as far as there is room, and the tooltip.
static void checkPlayers() {
    using namespace tis;
    using players::Button;
    using players::Track;
    const auto cover=std::make_shared<Bitmap>(40,20,PixelFormat32bppPARGB);
    Graphics(cover.get()).Clear(Color(0xff0000ff));
    const auto played=[&](PCWSTR player,PCWSTR title,bool playing) {return std::make_shared<const Track>(Track{player,title,L"Artist",cover,playing,true,true});};
    layout={};
    layout.style.playing=true;
    layout.groups.push_back({L"Group",{blackTile(L"A"),blackTile(L"B"),blackTile(L"C")}});
    auto& tiles=layout.groups[0].tiles;
    tiles[1].app.link=L"C:\\Programs\\Player\\player.exe";
    tiles[2].children={blackTile(L"D")};
    heard={played(L"a",L"First",true),played(L"A",L"Second",false),played(L"player.exe",L"Third",false),played(L"D",L"Fourth",true),played(L"E",L"Fifth",true)};
    sortPlayers();
    const auto first=noticeOf(tiles[0]),byProgram=noticeOf(tiles[1]),folder=noticeOf(tiles[2]),inside=noticeOf(tiles[2].children[0]);
    assert(first.track==heard[0] && byProgram.track==heard[2] && !folder.track && inside.track==heard[3]);
    layout.style.labels=Always;
    tiles[0].title=L"Label";
    assert(TileTip::text(layout.style,tiles[0],first)==L"A\nFirst – Artist" && TileTip::text(layout.style,tiles[0]).empty());
    auto noticed=first;
    noticed.count=1;
    noticed.latest={{1,1,L"Message",{}}};
    assert(TileTip::text(layout.style,tiles[0],noticed)==L"A, 1 notification\nFirst – Artist\nMessage");
    // The tooltip follows the track under a pointer that stays still, and goes with it.
    hwnd=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,300,300,nullptr,nullptr,nullptr,nullptr);
    const auto point=[] {
        const Hit pointed{TileHit,0,0,{0,0,124,124}};
        tileTip.track(pointed,{hwnd,WM_MOUSEMOVE,0,0,0,{}});
        hover=pointed;
    };
    const auto told=[] {
        wchar_t text[200]{};
        auto tool=tileTip.tool;
        tool.lpszText=text;
        SendMessageW(tileTip.window,TTM_GETTEXTW,ARRAYSIZE(text),reinterpret_cast<LPARAM>(&tool));
        return wstring(text);
    };
    point();
    assert(told()==L"A\nFirst – Artist");
    heard={played(L"A",L"Next",true)};
    sortPlayers();
    assert(told()==L"A\nNext – Artist");
    hover={};
    heard={played(L"A",L"Last",true)};
    sortPlayers();
    assert(told().empty());
    point();
    assert(told()==L"A\nLast – Artist");
    // A tile has a choice of its own. Nothing is kept once no tile wants it.
    const auto shows=[&](bool general,int own) {
        layout.style.playing=general;
        tiles[0].playing=own;
        return noticeOf(tiles[0]).track!=nullptr;
    };
    assert(!shows(true,0) && wantsPlayers() && !shows(false,UseGlobal) && !wantsPlayers());
    assert(shows(false,1) && wantsPlayers());
    readPlayers();
    assert(!heard.empty() && told()==L"A\nLast – Artist");
    tiles[0].playing=UseGlobal;
    readPlayers();
    assert(heard.empty() && tracks.empty() && told().empty());
    hover={};
    DestroyWindow(hwnd); // With its tooltip.
    hwnd=tileTip.window=nullptr;
    layout={};

    // The buttons: none on a tile of one place across, and only those that the player has.
    const auto place=[](bool toggles,bool skips,Span size,Button button) {
        Track track;
        track.toggles=toggles;
        track.skips=skips;
        return playerButton(track,{0,0,static_cast<float>(size.across*128-4),static_cast<float>(size.down*128-4)},size,button);
    };
    assert(place(true,true,{1,1},Button::Toggle).IsEmptyArea() && place(true,true,{1,2},Button::Next).IsEmptyArea());
    assert(place(false,true,{2,1},Button::Toggle).IsEmptyArea() && place(true,false,{2,1},Button::Next).IsEmptyArea() && place(true,true,{2,1},Button::None).IsEmptyArea());
    const auto toggle=place(true,true,{2,1},Button::Toggle),next=place(true,true,{2,1},Button::Next);
    // The mouse finds them, on a tile of the menu and on one of an open folder.
    layout.style.playing=true;
    layout.groups.push_back({L"Group",{blackTile(L"A"),blackTile(L"B")}});
    layout.groups[0].tiles[0].width=2;
    layout.groups[0].tiles[1].children={blackTile(L"C"),blackTile(L"A")};
    layout.groups[0].tiles[1].children[1].width=2;
    tracks[L"A"]=first.track;
    const auto aim=[&](int index,int child,float x,float y) {return aimed({TileHit,0,index,{0,0,252,124},child},{x,y},3).button;};
    assert(aim(0,-1,toggle.X+4,toggle.Y+4)==Button::Toggle && aim(0,-1,next.X+4,next.Y+4)==Button::Next && aim(0,-1,60,60)==Button::None);
    assert(aim(1,1,next.X+4,next.Y+4)==Button::Next && aim(1,0,next.X+4,next.Y+4)==Button::None && aim(1,-1,next.X+4,next.Y+4)==Button::None);
    tracks.clear();
    layout={};
    assert(toggle.GetRight()==next.X && next.GetRight()<252 && next.GetBottom()<124 && place(true,false,{2,1},Button::Toggle).Equals(next));

    const auto count=[](Span size,const Notice& notice,const Rect& part,auto test) {return noticedPoints(size,notice,part,test);};
    const auto blue=[](const Color& pixel) {return pixel.GetBlue()>200 && pixel.GetRed()<40;};
    const auto lit=[](const Color& pixel) {return pixel.GetRed()>30;};
    const auto rect=[](const RectF& r) {return Rect(static_cast<int>(r.X),static_cast<int>(r.Y),static_cast<int>(r.Width),static_cast<int>(r.Height));};
    const Rect corner(0,0,34,34),words(130,6,116,50),middle(46,46,32,32);
    // One place: the cover fills the tile, the icon is in its corner.
    assert(count({1,1},first,{40,40,84,84},blue)==84*84 && count({1,1},first,corner,isRed)>500 && count({1,1},first,middle,isRed)==0);
    // Two places: the cover is a square on the left, with the words and the buttons beside it.
    assert(count({2,1},first,{40,40,84,84},blue)==84*84 && count({2,1},first,{126,0,126,124},blue)==0);
    assert(count({2,1},first,words,isWhite)>60 && count({2,1},first,rect(toggle),isWhite)>10 && count({2,1},first,rect(next),isWhite)>10);
    auto pointed=first;
    pointed.pointed=Button::Next;
    assert(count({2,1},pointed,rect(next),lit)>count({2,1},first,rect(next),lit)+300);
    assert(count({2,1},pointed,rect(toggle),lit)==count({2,1},first,rect(toggle),lit));
    // A paused player offers to resume, and one without a cover leaves the icon where it would be.
    auto paused=first;
    auto track=*first.track;
    track.playing=false;
    track.cover.reset();
    paused.track=std::make_shared<const Track>(track);
    assert(count({2,1},paused,rect(toggle),isWhite)!=count({2,1},first,rect(toggle),isWhite));
    assert(count({2,1},paused,middle,isRed)==32*32 && count({2,1},paused,words,isWhite)==count({2,1},first,words,isWhite));
    // Two places by two: the cover fills the tile, the words are over its bottom.
    assert(count({2,2},first,{40,40,212,160},blue)==212*160 && count({2,2},first,{0,208,180,44},isWhite)>60);
    std::cout << "PASS players: owner of each, folders, general and own settings, tooltip, cover, words and buttons on the tile\n";
}

// The card of a widget: what its template and its data say, where its elements stand, then the
// tile that shows it.
static void checkWidgets() {
    using namespace tis;
    using cards::Element;
    using cards::Kind;
    const auto body=[](const wstring& elements,const wstring& data=L"",const cards::Host& host={}) {
        return cards::read(L"{\"type\":\"AdaptiveCard\",\"body\":["+elements+L"]}",data,host).children;
    };
    const auto text=[&](const wstring& value,const wstring& data=L"",const cards::Host& host={}) {
        const auto read=body(L"{\"type\":\"TextBlock\",\"text\":\""+value+L"\"}",data,host);
        assert(read.size()==1 && read[0].kind==Kind::Text);
        return read[0].text;
    };
    // The template language.
    const wstring data=L"{\"town\":\"Springfield\",\"now\":{\"degrees\":10.5},\"days\":[{\"name\":\"Mon\"},{\"name\":\"Tue\"}],\"none\":\"\",\"yes\":true}";
    assert(text(L"Plain")==L"Plain" && text(L"In ${town}: ${now.degrees}°",data)==L"In Springfield: 10.5°");
    assert(text(L"${days[1].name}${days[7].name}${missing.name}",data)==L"Tue" && text(L"**Win** + ${",data)==L"Win + ${");
    assert(text(L"${if(yes && !none == false, 'a}', \\\"b\\\")}",data)==L"a}" && text(L"${none == '' ? 'empty' : town}",data)==L"empty");
    assert(text(L"${if(now.degrees >= 10.5 || missing, if(now.degrees < 3, 1, 2), 3)}",data)==L"2");
    assert(text(L"${$host.hostTheme}")==L"dark" && text(L"${$host.hostTheme}",{},{true})==L"light" && text(L"${if($host.isHeaderSupported, 'header', 'none')}")==L"none");
    assert(text(L"${$host.widgetSize}")==L"small" && text(L"${$host.widgetSize}",{},{false,1})==L"medium" && text(L"${$host.widgetSize}",{},{false,2})==L"large");
    assert(text(L"a${unknown(1)}b${1 +}c${('x'}")==L"abc"); // What cannot be understood gives nothing.
    assert(text(L"${"+wstring(5000,L'!')+L"yes}",data).empty() && text(L"${"+wstring(5000,L'(')+L"}").empty());
    assert(text(L"-5° (-3) 10-15 non-stop - 7")==L"\x2212" L"5° (\x2212" L"3) 10-15 non-stop - 7"); // No line ends after a true minus.
    // Dates are in the time zone and the format of the user.
    SYSTEMTIME utc{2027,1,0,2,16,0,0,0},local{};
    assert(SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local));
    wchar_t day[100]{},hour[100]{};
    assert(GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,DATE_SHORTDATE,&local,nullptr,day,100,nullptr) && GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,TIME_NOSECONDS,&local,nullptr,hour,100));
    assert(text(L"{{DATE(2027-01-02T16:00:00Z)}} at {{TIME(2027-01-02T18:30:00+02:30)}}")==wstring(day)+L" at "+hour);
    assert(text(L"{{DATE(soon)}} {{TIME(")==L"soon {{TIME(");
    // Elements: some are left out, others are repeated for a list.
    auto read=body(L"{\"type\":\"Container\",\"$data\":\"${days}\",\"$when\":\"${$index == 1}\",\"items\":[{\"type\":\"TextBlock\",\"text\":\"${name} ${$root.town}\"}]},"
        L"{\"type\":\"Input.Text\",\"id\":\"field\"},{\"type\":\"TextBlock\",\"isVisible\":false,\"text\":\"x\"},"
        L"{\"type\":\"RichTextBlock\",\"inlines\":[{\"type\":\"TextRun\",\"text\":\"One\",\"color\":\"Accent\"},\" two\"]}",data);
    assert(read.size()==2 && read[0].children.size()==1 && read[0].children[0].text==L"Tue Springfield");
    assert(read[1].text==L"One two" && read[1].tint==cards::Tint::Accent && read[1].wraps);
    // The page of a card: its own, or else the first one inside. Only a web page is opened.
    const auto opens=[&](const wstring& own,const wstring& inside) {
        const auto action=[](const wstring& address) {return L"\"selectAction\":{\"type\":\"Action.OpenUrl\",\"url\":\""+address+L"\"}";};
        return cards::link(cards::read(L"{"+action(own)+L",\"body\":[{\"type\":\"TextBlock\"},{\"type\":\"Container\",\"items\":[{\"type\":\"TextBlock\","+action(inside)+L"}]}]}",data,{}));
    };
    assert(opens(L"${if($host.isUserContextAuthenticated, 'https://example.com/a', 'https://example.com/b')}",L"https://example.com/c")==L"https://example.com/b");
    assert(opens(L"example-widget://a",L"https://example.com/c")==L"https://example.com/c" && opens(L"file:///C:/a.exe",L"C:\\\\a.exe").empty());
    for (const wchar_t* broken:{L"",L"[]",L"{\"body\":"}) {
        bool refused=false;
        try {cards::read(broken,{},{});} catch (const winrt::hresult_error&) {refused=true;}
        assert(refused);
    }

    // Places, in a card of 300 units with a margin of 14.
    const auto place=[](cards::Card& card,float w,float h) {
        Bitmap sheet(1,1,PixelFormat32bppPARGB);
        Graphics g(&sheet);
        cards::draw(g,card,RectF(0,0,w,h));
        return card.shapes;
    };
    const auto at=[](const RectF& area,float x,float y,float w,float h) {
        const auto close=[](float a,float b) {return std::abs(a-b)<.6f;};
        return close(area.X,x) && close(area.Y,y) && close(area.Width,w) && close(area.Height,h);
    };
    const wstring picture=L"{\"type\":\"Image\",\"url\":\"https://example.com/a.png\",\"width\":\"60px\",\"height\":\"30px\"}";
    cards::Card card;
    card.body=cards::read(L"{\"body\":[{\"type\":\"ColumnSet\",\"columns\":["
        L"{\"type\":\"Column\",\"width\":\"auto\",\"style\":\"emphasis\",\"items\":["+picture+L"]},"
        L"{\"type\":\"Column\",\"width\":\"40px\",\"style\":\"emphasis\",\"spacing\":\"none\",\"items\":[]},"
        L"{\"type\":\"Column\",\"width\":2,\"style\":\"emphasis\",\"minHeight\":\"50px\"},"
        L"{\"type\":\"Column\",\"style\":\"emphasis\",\"verticalContentAlignment\":\"bottom\",\"items\":[{\"type\":\"Image\",\"url\":\"https://example.com/b.png\",\"width\":\"10px\",\"height\":\"10px\",\"horizontalAlignment\":\"right\"}]}]},"
        L"{\"type\":\"Container\",\"style\":\"emphasis\",\"height\":\"stretch\",\"spacing\":\"large\",\"separator\":true,\"items\":[]}]}",{},{});
    assert((cards::addresses(card.body)==std::set<wstring>{L"https://example.com/a.png",L"https://example.com/b.png"}));
    card.height=146;
    auto shapes=place(card,300,146);
    // 272 units: 60 for the picture, 40, twice 8 between the others, then two shares and one.
    assert(card.scale==1 && shapes.size()==8);
    assert(at(shapes[0].area,14,14,60,50) && at(shapes[1].area,14,14,60,30) && at(shapes[2].area,74,14,40,50));
    assert(at(shapes[3].area,122,14,104,50) && at(shapes[4].area,234,14,52,50) && at(shapes[5].area,276,54,10,10));
    assert(shapes[6].line && at(shapes[6].area,14,74,272,1) && at(shapes[7].area,14,84,272,48));
    // A wider tile gives the same scale and more room, a larger one a larger scale. The
    // proportions of the widget are those of a tile of two places across.
    place(card,380,124);
    assert(std::abs(card.scale-124.f/146)<.001f && std::abs(card.shapes[6].area.Width-(380/card.scale-28))<.6f);
    card.height=304;
    place(card,252,252);
    assert(std::abs(card.scale-252.f/304)<.001f);
    // A picture that cannot be shown leaves no place. One that is on its way keeps it.
    card.height=146;
    card.room={};
    card.pictures[L"https://example.com/a.png"]={};
    shapes=place(card,300,146);
    assert(at(shapes[1].area,14,14,0,0) && at(shapes[2].area,14,14,40,50));
    // Too much for the height: the card shrinks, down to a limit.
    cards::Card tall;
    tall.height=146;
    wstring lines;
    for (int i=0;i<7;++i) lines+=wstring(i?L",":L"")+L"{\"type\":\"TextBlock\",\"spacing\":\"none\",\"text\":\"Line\"}";
    tall.body.children=body(lines);
    place(tall,300,146);
    assert(tall.scale<1 && tall.scale>.9f && tall.shapes.back().area.GetBottom()<=146/tall.scale-14);
    tall.body.children=body(lines+L","+lines+L","+lines);
    tall.room={};
    place(tall,300,146);
    assert(tall.scale<=.7f && tall.scale>.6f);

    // What a card says in the place of a tile: a line for each text, one for each row of a table,
    // both sides of a match before what they share. Neither links nor blanks.
    const auto word=[](const wstring& value,const wstring& more=L"") {return L"{\"type\":\"TextBlock\",\"text\":\""+value+L"\""+more+L"}";};
    const auto row=[](std::initializer_list<wstring> columns) {
        wstring all;
        for (const auto& items:columns) all+=(all.empty()?L"":L",")+(L"{\"type\":\"Column\",\"items\":["+items)+L"]}";
        return L"{\"type\":\"ColumnSet\",\"columns\":["+all+L"]}";
    };
    const auto says=[&](const wstring& elements) {
        cards::Element all;
        all.children=body(elements);
        wstring lines;
        for (const auto& line:cards::summary(all)) {
            lines+=line.front().title?L"/*":L"/";
            for (const auto& one:line) lines+=(&one==&line.front()?L"":L"+")+one.text;
        }
        return lines;
    };
    const wstring titled=word(L"Title",L",\"$when\":\"${!$host.isHeaderSupported}\"");
    assert(says(titled+L","+word(L" ")+L","+word(L"Text")+L","+word(L"More",L",\"color\":\"accent\""))==L"/*Title/Text");
    assert(says(row({word(L"A")+L","+word(L"Details"),picture,word(L"1")+L","+word(L"2")}))==L"/A+1");
    assert(says(row({word(L"Home"),word(L"17:00")+L","+word(L"Today"),word(L"Away")}))==L"/Home/Away/17:00/Today");

    // A vector picture is drawn whole and with its proportions, whatever size it names.
    for (const char* size:{"","width='20' height='10'","width='2cm' height='1cm' viewBox='0 0 20 10'"}) {
        const auto vector=tis::picture("<?xml version='1.0'?><svg xmlns='http://www.w3.org/2000/svg' "+std::string(*size?size:"viewBox='0 0 20 10'")+"><rect width='20' height='10' fill='#f00'/></svg>");
        assert(vector && vector->GetWidth()==256 && vector->GetHeight()==256);
        assert(std::abs(points(*vector,{0,0,256,256},[](const Color& pixel) {return pixel.GetA()==255 && pixel.GetRed()==255;})-256*128)<600);
    }
    for (const char* broken:{"","<svg","<svg xmlns='http://www.w3.org/2000/svg'><rect","words"}) assert(!tis::picture(std::string(broken)));

    // A widget takes the size wanted, or the nearest one that it has. All until they are known.
    assert(widgets::nearest({0,1,2},1)==1 && widgets::nearest({0,2},1)==0 && widgets::nearest({1,2},0)==1 && widgets::nearest({0},2)==0);
    assert((widgets::sizes(L"Unknown")==vector<int>{0,1,2}));

    // The tile. Its icon opens the size chosen, on the ground of an open folder.
    Appearance style;
    style.labels=Always;
    Tile tile;
    tile.app={L"A",L"Forecast",{}};
    tile.title=L"Label";
    tile.color=0;
    tile.opacity=100;
    assert(!widgetOf(style,tile,{2,2}) && TileTip::text(style,tile).empty());
    tile.app.id=L"widget:Weather";
    assert(!cardOf(style,tile,{2,2}) && TileTip::text(style,tile)==L"Forecast");
    const auto asks=[&](Span size,int widget,bool light) {return widgetOf(style,tile,size)==widgets::Choice{L"Weather",widget,light};};
    assert(asks({1,1},largestWidget,false));
    tile.opens=0;
    assert(asks({1,1},0,false) && asks({3,3},0,false) && asks({3,1},largestWidget,false));
    tile.app.id=L"widget:App!!Widgets!!WeatherWidget";
    const auto weather=[&](Span size,int widget) {return widgetOf(style,tile,size)==widgets::Choice{tile.app.id.substr(7),widget,false};};
    assert(weather({1,1},0) && weather({3,3},largestWidget));
    tile.app.id=L"widget:Weather";
    tile.opens=largestWidget;
    style.folderColor=0xffffff;
    style.folderOpacity=100;
    assert(asks({1,1},2,true) && asks({3,3},2,true));
    // In full, a larger tile shows the widget larger when it can: two places each way and three
    // have the same size of it. The ground is the one of the tile.
    tile.full=true;
    assert(asks({2,1},0,false) && asks({2,2},1,false) && asks({2,3},2,false));
    assert(asks({3,1},0,false) && asks({3,2},0,false) && asks({3,3},1,false));
    tile.color=0xffffff;
    assert(asks({2,3},2,true));
    tile.opacity=20;
    assert(asks({2,3},2,false)); // The menu behind it is dark.
    tile.color=0;
    tile.opacity=100;
    tile.full=false;
    // Its icon grows with the smaller side of the tile, unless it has a zoom of its own.
    for (const auto& [wide,high,places]:{std::tuple{1,1,1},{3,1,1},{2,3,2},{3,3,3}}) {
        tile.width=wide;
        tile.height=high;
        assert(iconZoom(style,tile)==places*style.zoom);
        tile.scale=40;
        assert(iconZoom(style,tile)==40);
        tile.scale=0;
    }
    const auto icon=std::make_shared<Bitmap>(32,32,PixelFormat32bppPARGB),photo=std::make_shared<Bitmap>(60,30,PixelFormat32bppPARGB);
    {Graphics g(icon.get());g.Clear(Color(0xffff0000));}
    {Graphics g(photo.get());g.Clear(Color(0xff00ff00));}
    cards::Card shown;
    shown.body.children=body(picture+L","+titled+L","+row({word(L"10",L",\"size\":\"extraLarge\""),word(L"°C"),word(L"Rain")}));
    shown.pictures[L"https://example.com/a.png"]=photo;
    // The same with the days to come, and without the last word.
    cards::Card longer=shown,silent=shown;
    const wstring coming=picture+L","+word(L"Mon")+L","+word(L"8°")+L","+word(L"4°");
    longer.body.children=body(picture+L","+titled+L","+row({word(L"10",L",\"size\":\"extraLarge\""),word(L"°C"),word(L"Rain")})+L","+row({coming,coming,coming,coming,coming}));
    silent.body.children=body(picture+L","+titled+L","+row({word(L"10",L",\"size\":\"extraLarge\""),word(L"°C")}));
    const auto count=[&](Span size,const cards::Card* content,TilePart part,auto test) {
        const int w=size.across*128-4,h=size.down*128-4;
        tile.width=size.across;
        tile.height=size.down;
        Bitmap bitmap(w,h,PixelFormat32bppPARGB);
        {
            Graphics g(&bitmap);
            drawTile(g,style,tile,icon,RectF(0,0,static_cast<float>(w),static_cast<float>(h)),false,false,size,part,{},content);
        }
        return points(bitmap,{0,0,w,h},test);
    };
    const auto red=[](const Color& pixel) {return pixel.GetRed()>200 && pixel.GetGreen()<40;};
    const auto green=[](const Color& pixel) {return pixel.GetGreen()>200 && pixel.GetRed()<40;};
    const auto white=[](const Color& pixel) {return pixel.GetRed()>160 && pixel.GetGreen()>160;};
    constexpr auto Whole=TilePart::Whole,Ground=TilePart::Ground,Caption=TilePart::Caption;
    for (const Span size:{Span{1,1},{2,1},{1,2},{2,3},{3,2},{3,3}}) {
        // The icon, square and as large as its places, with the words in what is left of the tile.
        const bool square=size.across==size.down;
        const int places=std::min(size.across,size.down),side=(places*128-4)*50/100;
        const int whole=count(size,&shown,Whole,red);
        assert(std::abs(whole-side*side)<side*4 && count(size,&shown,Ground,red)==whole && count(size,&shown,Caption,red)==0);
        assert(count(size,&shown,Whole,green)==0); // The pictures of a card wait for it to open.
        assert(count(size,&shown,Ground,white)==0 && (square || count(size,&shown,Caption,white)>40));
        // Without its card, the name takes the same place.
        assert(count(size,nullptr,Whole,red)==whole && count(size,nullptr,Ground,white)==0 && (square || count(size,nullptr,Whole,white)>40));
        // The label is for a tile that has no words.
        style.labels=Never;
        assert(!square || count(size,&shown,Whole,white)==0);
        // The weather shows the sky of now, never stretched, with its degrees. A large tile ends with the days to come.
        const auto id=std::exchange(tile.app.id,L"widget:App!!Widgets!!WeatherWidget");
        assert(count(size,&shown,Whole,red)==0 && count(size,&shown,Ground,green)>300 && count(size,&shown,Ground,white)==0);
        assert(count(size,&shown,Caption,white)>15 && count(size,nullptr,Ground,red)==whole);
        const int days=size.across*size.down<5?0:size.across==2?4:5,skies=count(size,&longer,Ground,green)-days*32*16;
        assert(skies>300 && skies<=60*30 && count(size,&longer,Ground,white)==0 && (days==0 || count(size,&longer,Caption,white)>count(size,&shown,Caption,white)));
        assert((size.across==1 && size.down==1) || count(size,&shown,Caption,white)>count(size,&silent,Caption,white));
        tile.app.id=id;
        style.labels=Always;
    }
    // In full, the widget fills the tile, without an icon or a label. Until it comes, its name does.
    tile.full=true;
    shown.height=146;
    const int photos=static_cast<int>(1800*(252.f/300)*(252.f/300));
    assert(count({2,1},&shown,Whole,red)==0 && std::abs(count({2,1},&shown,Whole,green)-photos)<100 && count({2,1},&shown,Whole,white)>20);
    assert(count({2,1},&shown,Ground,white)==0 && count({2,1},&shown,Ground,green)>1000);
    assert(count({2,1},&shown,Caption,green)==0 && count({2,1},&shown,Caption,white)>20);
    assert(count({2,1},nullptr,Whole,red)==0 && count({2,1},nullptr,Whole,white)>40 && count({2,1},nullptr,Ground,white)==0);
    std::cout << "PASS widgets: template language, dates, elements, places, scale, page to open, summary, vector pictures, icon and words of each shape of tile, sky and days of the weather, size asked for in full\n";
}

// A partial repaint has to erase the old floating tile and draw its new
// position exactly as in a full frame, including at a fractional DPI scale.
static void checkMotionPatch(float scale,bool group) {
    using namespace tis;
    dpi=scale;
    const auto w=static_cast<int>(width*dpi),h=static_cast<int>(height*dpi);
    arrangeHits();
    const int pitch=width==1600?112:128;
    const auto kind=group?Heading:TileHit;
    pressed=*std::find_if(hits.begin(),hits.end(),[kind](const Hit& hit){return hit.kind==kind;});
    down={pressed.rect.X+62,pressed.rect.Y+24};
    auto& first=layout.groups[pressed.group];
    const auto original=first.tiles;
    for (size_t i=0;i<first.tiles.size();++i) {
        auto& t=first.tiles[i];
        t.labels=i==0?Always:Never;
        t.opacity=100;
        t.color=0x215276+static_cast<unsigned>(i)*0x100000;
    }
    Bitmap before(w,h,PixelFormat32bppPARGB),after(w,h,PixelFormat32bppPARGB),still(w,h,PixelFormat32bppPARGB);
    Color hoverFill;
    if (!group) {
        hover=pressed;
        {Graphics g(&still);draw(g);}
        assert(still.GetPixel(static_cast<int>(96*scale),static_cast<int>(122*scale),&hoverFill)==Ok);
        hover={};
    }
    dragging=true;
    gesture=std::make_unique<Gesture>();
    gesture->pointer={down.X+24,down.Y};
    {Graphics g(&before);draw(g);}
    auto a=pixelBounds(motionBounds());
    gesture->pointer={down.X+254,down.Y+12};
    if (!group) {
        auto groups=layout.groups;
        std::swap(groups[0].tiles[0],groups[0].tiles[2]);
        gesture->to=reorder::Positions(groups,gesture->original);
    }
    gesture->valid=true;
    auto b=pixelBounds(motionBounds());
    RECT area{};
    UnionRect(&area,&a,&b);
    assert(area.left>0 && area.top>0 && area.right<w/2 && area.bottom<h/2);
    {Graphics g(&after);draw(g);}
    const auto pixel=[&](int x,int y) {
        Color c;
        assert(after.GetPixel(static_cast<int>(static_cast<float>(x)*scale),
                              static_cast<int>(static_cast<float>(y)*scale),&c)==Ok);
        return c.GetValue()&0xffffffu;
    };
    const auto hasText=[&](const Rect& rect) {
        for (int y=rect.Y;y<rect.GetBottom();++y) for (int x=rect.X;x<rect.GetRight();++x)
            if ((pixel(x,y)&0xf0f0f0u)==0xf0f0f0u) return true;
        return false;
    };
    gesture->startDrop(first);
    // There is no coloured slot in the space left by the lifted item.
    if (group) {
        assert(pixel(88,80)==layout.style.tint);
        assert(hasText({340,68,150,50}));
        for (int i=0;i<6;++i) {
            const int x=340+pitch*(i%3),y=124+pitch*(i/3);
            assert(pixel(x+10,y+10)==first.tiles[i].color);
            const auto& start=gesture->from.lookup(first,i);
            assert(start.X==static_cast<float>(x) && start.Y==static_cast<float>(y));
        }
    } else {
        assert(pixel(344,115)==layout.style.tint);
        // Dragging keeps the hover highlight and the configured caption.
        const auto light=pixel(350,134);
        assert(light==(hoverFill.GetValue()&0xffffffu) && light!=first.tiles[0].color);
        assert((pixel(340,140)&0xc0c0c0u)==0xc0c0c0u);
        assert(hasText({346,124+pitch-27,pitch-12,20}));
        // The caption is the same as on the still tile, smoothed the way Windows smooths text.
        const auto at=[scale](float n) {return static_cast<int>(n*scale);};
        const RECT place{at(pressed.rect.X),at(pressed.rect.Y),at(pressed.rect.GetRight()),at(pressed.rect.GetBottom())};
        const int right=at(254),lower=at(12),edge=at(4),line=place.bottom-at(22);
        Color ground;
        assert(still.GetPixel(place.left+edge,line,&ground)==Ok);
        const auto covered=[](int value,int empty) {return static_cast<double>(value-empty)/(255-empty);};
        bool fringed=false;
        for (int y=line;y<place.bottom-edge;++y) for (int x=place.left+edge;x<place.right-edge;++x) {
            Color rest,held;
            assert(still.GetPixel(x,y,&rest)==Ok && after.GetPixel(x+right,y+lower,&held)==Ok);
            assert(rest.GetValue()==held.GetValue());
            if (std::abs(covered(rest.GetR(),ground.GetR())-covered(rest.GetB(),ground.GetB()))>.1) fringed=true;
        }
        assert(fringed==(textSmoothing()==TextRenderingHintClearTypeGridFit));
    }
    Bitmap patch(area.right-area.left,area.bottom-area.top,PixelFormat32bppPARGB);
    {
        Graphics g(&patch);
        g.TranslateTransform(-static_cast<float>(area.left),-static_cast<float>(area.top));
        draw(g);
    }
    int changed=0;
    for (int y=0;y<h;y+=5) for (int x=0;x<w;x+=5) {
        Color oldPixel,full,result;
        assert(before.GetPixel(x,y,&oldPixel)==Ok && after.GetPixel(x,y,&full)==Ok);
        result=oldPixel;
        if (PtInRect(&area,{x,y}))
            assert(patch.GetPixel(x-area.left,y-area.top,&result)==Ok);
        assert(full.GetValue()==result.GetValue());
        if (oldPixel.GetValue()!=full.GetValue()) ++changed;
    }
    assert(changed>100);
    gesture.reset();
    first.tiles=original;
    pressed={};
    dragging=false;
    dpi=1;
}

int main(int argc,char**) {
    checkPowerOptions();
    checkSearch();
    checkProgramTree();
    checkSearchMenu();
    checkSettingsSearch();
    checkStartLayout();
    checkCommands();
    checkPersonalization();
    checkSearchPin();
    checkFourColumns();
    checkGroupSlots();
    checkReorder();
    checkNewGroup();
    checkLastTile();
    checkFlexibleLayout();
    checkScrolling();
    checkRowAlignment();
    checkEmptyPlaces();
    checkTileSizes();
    using namespace tis;
    checkMenuFade();
    checkMenuPlace();
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 1;
    ULONG_PTR token{};
    GdiplusStartupInput input;
    if (GdiplusStartup(&token,&input,nullptr)!=Ok) return 2;
    checkBlur();
    checkTileLabels();
    checkNotifications();
    checkPlayers();
    checkWidgets();
    checkFolderGrid();
    checkFolderGroups();
    checkFolderRows();
    checkFolderIcon();
    checkFolderFill();
    checkFolderGestures();
    width=1600; height=1000;
    buttonOK=true;
    vector<App> sample;
    if (argc>1) {
        HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        catalog=refresh(stop).catalog;
        CloseHandle(stop);
    }
    for (auto s : {L"Table of the characters",L"Settings",L"Calculator",L"Paint",L"Git Bash",L"Outlook",L"File Explorer",L"Notepad",L"Snipping Tool",L"Windows Security"}) {
        App app{s,s,L""};
        for (auto& a : catalog) if (a.name==s) app={a.id,a.name,L""};
        sample.push_back(app);
    }
    layout.sync(sample);
    layout.groups[0].name=L"Everyday"; layout.groups[0].tiles[0].labels=Always;
    layout.groups.push_back({L"Work",{},true});
    for (int i=0;i<4;i++) layout.move(0,6,1,i);
    layout.sync({{L"New",L"Windows Backup",L""}});
    for (int screen:{2880,1920,1600}) for (int n : {5,4,3}) {
        width=static_cast<float>(screen);
        const int expected=screen==1600?(n==3?108:n==4?80:124):
                           screen==1920?(n==3?124:n==4?100:79):124;
        layout.style.columns=n;
        arrangeHits();
        assert(at({25,height-24}).kind==Power);
        assert(at({25,height-72}).kind==Account);
        assert(at({25,height-120}).kind==WindowsSettings);
        assert(at({25,height-168}).kind==Style);
        assert(at({25,height-216}).kind==Photos);
        assert(at({25,height-264}).kind==Docs);
        assert(at({25,28}).kind==Applications && at({25,76}).kind==Refresh);
        assert(at({25,124}).kind==Nothing && at({25,172}).kind==Nothing);
        vector<RectF> first;
        for (auto& h : hits) {
            if (h.kind!=TileHit) continue;
            assert(h.rect.Width==static_cast<float>(expected) && h.rect.Height==h.rect.Width);
            assert(h.rect.GetRight()<=width);
            if (h.group==0) first.push_back(h.rect);
        }
        assert(first.size()==6 && first[n].Y>first[0].Y && first[n-1].Y==first[0].Y);
        assert(first[0].X==first[n].X);
    }
    // A low menu keeps the buttons it has room for: the two at the top, then those at the bottom.
    const float tall=height;
    for (const auto& [low,buttons]:{std::pair(400.f,8),std::pair(300.f,6),std::pair(96.f,2)}) {
        height=low;
        arrangeHits();
        assert(std::count_if(hits.begin(),hits.end(),[](const Hit& h) {return h.kind>=Applications;})==buttons);
        assert(at({25,76}).kind==Refresh && (low<150 || at({25,low-24}).kind==Power));
    }
    height=tall;
    if (argc>1) {
        for (auto& group : layout.groups) for (auto& t : group.tiles) {
            for (auto& a : catalog) if (a.name==t.app.name) t.app.id=a.id;
            images[key(t)]=picture(t);
        }
        layout.save(L"fixture.json");
    }
    {
        Bitmap canvas((int)width,(int)height,PixelFormat32bppARGB);
        Graphics g(&canvas);
        auto before=Clock::now();
        arrangeHits();
        draw(g);
        std::cout << "Offscreen first paint (ms) " << millis(before) << '\n';
        CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
        if (canvas.Save(L"render.png",&png)!=Ok) return 3;
        before=Clock::now();
        for (int i=0;i<20;i++) {g.ResetTransform();arrangeHits();draw(g);}
        std::cout << "Offscreen mean repaint (ms) " << millis(before)/20 << '\n';
        for (bool open : {false,true,false}) {
            if (open) drawer=std::make_unique<Tree>(SizeF(width,height));
            else drawer.reset();
            g.ResetTransform();
            draw(g);
            for (int y : {28,76,124}) {
                Color pixel;
                assert(canvas.GetPixel(2,y,&pixel)==Ok);
                assert((pixel.GetValue()==0xff1895db)==(open && y==28));
            }
        }
        std::cout << "PASS sidebar selection only while all applications are open\n";
    }
    for (float screen:{1600.f,1920.f}) for (float scale:{1.f,1.5f}) {
        width=screen;
        checkMotionPatch(scale,false);
        checkMotionPatch(scale,true);
    }
    std::cout << "PASS hover, full group, landing, clear slot, unchanged caption and clipped repaint at 100% and 150%\n";
    images.clear();
    releaseCaptionFont();
    GdiplusShutdown(token);
    RoUninitialize();
}
