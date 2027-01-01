#include "platform.h"
#include "app_paths.h"
#include "sidebar_menu.h"
#include "start_actions.h"
#include "language.h"
#include "icons.h"
#include "svg.h"
#include "widgets.h"
#include <wil/resource.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <propsys.h>
#include <propkey.h>
#include <wrl/client.h>
#include <roapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <type_traits>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Data.Xml.Dom.h>

namespace tis {
namespace {
using Microsoft::WRL::ComPtr;
// The native engine behind Export-StartLayout (StartTileData.dll), called directly so
// no powershell.exe is spawned. Internal, so every use is guarded and may return nothing.
struct IStartLayoutCmdlet : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE ExportStartLayout(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ExportStartLayoutWithDesktopApplicationIDs(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ValidateLayoutFile(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ExportEdgeAssets(LPCWSTR) = 0;
};
const CLSID CLSID_StartLayoutCmdlet={0x75AB852C,0x0441,0x46D4,{0xA2,0x05,0xEF,0x0A,0x33,0xF9,0x82,0x55}};
const IID   IID_IStartLayoutCmdlet={0x0BAC4102,0x61E9,0x48A5,{0x93,0xDD,0xD2,0x95,0xAB,0xA6,0x53,0x69}};
wstring owned(PWSTR s) {
    wstring copy=s?s:L"";
    CoTaskMemFree(s);
    return copy;
}
// The AppsFolder property is a serialized absolute item ID list on Windows 11.
// Validate the full chain before passing it to the Shell.
wstring bestShortcut(IShellItem2* props,const PROPERTYKEY& key) {
    PROPVARIANT v{};
    if (FAILED(props->GetProperty(key,&v))) return {};
    wstring path;
    if (v.vt==VT_LPWSTR && v.pwszVal) path=v.pwszVal;
    if (v.vt==(VT_VECTOR|VT_UI1) || v.vt==VT_BLOB) {
        const auto data=v.vt==VT_BLOB?v.blob.pBlobData:v.caub.pElems;
        size_t size=v.vt==VT_BLOB?v.blob.cbSize:v.caub.cElems;
        size_t offset=0;
        while (data && offset+2<=size) {
            unsigned short len;
            memcpy(&len,data+offset,2);
            if (!len && offset && offset+2==size) {
                PWSTR file=nullptr;
                auto pidl=reinterpret_cast<PCIDLIST_ABSOLUTE>(data);
                if (SUCCEEDED(SHGetNameFromIDList(pidl,SIGDN_FILESYSPATH,&file))) path=owned(file);
            }
            if (len<2) break;
            offset+=len;
        }
    }
    PropVariantClear(&v);
    return path;
}
using ShellItems=std::map<wstring,ComPtr<IShellItem>,Insensitive>;
using Programs=decltype(ProgramCatalog::programs);
vector<App> enumerate(ShellItems& entries,ProgramTargets& targets,Programs& programs,HANDLE cancel) {
    vector<App> list;
    ComPtr<IShellItem> folder;
    ComPtr<IEnumShellItems> items;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(&folder))) ||
        FAILED(folder->BindToHandler(nullptr,BHID_EnumItems,IID_PPV_ARGS(&items)))) return list;
    PROPERTYKEY best{};
    bool hasBest=SUCCEEDED(PSGetPropertyKeyFromName(L"System.AppUserModel.BestShortcut",&best));
    while (WaitForSingleObject(cancel,0)==WAIT_TIMEOUT) {
        ComPtr<IShellItem> item;
        if (items->Next(1,&item,nullptr)!=S_OK) break;
        ComPtr<IShellItem2> props;
        PWSTR p=nullptr;
        if (FAILED(item.As(&props)) || FAILED(item->GetDisplayName(SIGDN_NORMALDISPLAY,&p))) continue;
        App a;
        a.name=owned(p);
        if (SUCCEEDED(props->GetString(PKEY_AppUserModel_ID,&p))) a.id=owned(p);
        if (a.id.empty() && SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING,&p))) a.id=owned(p);
        if (hasBest) a.link=bestShortcut(props.Get(),best);
        if (a.id.empty() || !entries.emplace(a.id,std::move(item)).second) continue;
        if (SUCCEEDED(props->GetString(PKEY_Link_TargetParsingPath,&p))) {
            const auto program=owned(p);
            programs.emplace(a.id,program);
            targets.emplace(program,a);
        }
        list.push_back(std::move(a));
    }
    std::sort(list.begin(),list.end(),[](auto& a,auto& b){return Insensitive{}(a.name,b.name);});
    return list;
}
// AppsFolder already contains packaged and system apps. Some classic
// shortcuts only appear in the user's or the shared Start menu tree.
void collectPrograms(vector<App>& apps,HANDLE cancel,CatalogReady publish,ProgramTargets& targets,Programs known) {
    auto programs=std::make_shared<ProgramCatalog>();
    programs->apps=apps;
    programs->programs=std::move(known);
    if (publish && !apps.empty()) publish(std::make_shared<const ProgramCatalog>(*programs));
    std::map<wstring,wstring,Insensitive> links;
    Ids ids;
    for (const auto& app:apps) {
        ids.insert(app.id);
        if (!app.link.empty()) links.emplace(app.link,app.id);
    }
    for (const auto* folder:{&FOLDERID_Programs,&FOLDERID_CommonPrograms}) {
        PWSTR p=nullptr;
        if (FAILED(SHGetKnownFolderPath(*folder,KF_FLAG_DONT_VERIFY,nullptr,&p))) continue;
        const fs::path root=owned(p);
        std::error_code ec;
        vector<wstring> parents;
        for (fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,ec),end;
             it!=end && !ec;it.increment(ec)) {
            if (WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT) return;
            const auto& file=it->path();
            const auto attributes=GetFileAttributesW(file.c_str());
            constexpr DWORD skipped=DWORD{FILE_ATTRIBUTE_REPARSE_POINT}|DWORD{FILE_ATTRIBUTE_HIDDEN};
            if (attributes==INVALID_FILE_ATTRIBUTES || (attributes&skipped)) {
                it.disable_recursion_pending();
                continue;
            }
            parents.resize(static_cast<size_t>(it.depth()));
            if (attributes&FILE_ATTRIBUTE_DIRECTORY) {
                SHFILEINFOW info{};
                SHGetFileInfoW(file.c_str(),0,&info,sizeof(info),SHGFI_DISPLAYNAME);
                parents.push_back(info.szDisplayName[0]?info.szDisplayName:file.filename().wstring());
                continue;
            }
            if (!same(file.extension().native(),L".lnk")) continue;
            const auto link=links.find(file.native());
            if (link!=links.end()) {
                programs->folders[link->second]=parents;
                continue;
            }
            auto app=resolveLink(file.native(),apps);
            if (app.id.empty()) continue;
            programs->folders.try_emplace(app.id,parents);
            if (!ids.insert(app.id).second) continue;
            ComPtr<IShellItem2> shortcut;
            PWSTR target=nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(file.c_str(),nullptr,IID_PPV_ARGS(&shortcut))) &&
                SUCCEEDED(shortcut->GetString(PKEY_Link_TargetParsingPath,&target))) {
                const auto program=owned(target);
                programs->programs.emplace(app.id,program);
                targets.emplace(program,app);
            }
            programs->apps.push_back(std::move(app));
        }
    }
    const auto registered=registeredPrograms(cancel);
    if (WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT) return;
    mergeRegisteredPrograms(apps,programs->apps,targets,registered);
    programs->complete=true;
    if (publish) publish(std::move(programs));
}

enum class PinState : unsigned char { Unknown, Pinned, Unpinned };
using start_actions::Action;
using start_actions::Labels;
std::mutex captionsMutex;
Labels captions;
Labels copyCaptions() {
    std::lock_guard lock(captionsMutex);
    return captions;
}
void keepCaptions(const Labels& labels) {
    std::lock_guard lock(captionsMutex);
    captions.remember(Action::Pin,labels.pin);
    captions.remember(Action::Unpin,labels.unpin);
}
wstring commandVerb(IContextMenu* context,UINT offset) {
    wchar_t verb[128]{};
    if (context->GetCommandString(offset,GCS_VERBW,nullptr,reinterpret_cast<char*>(verb),ARRAYSIZE(verb)-1)==S_OK)
        return verb;
    return {};
}
// Leading word of a menu label, '&' accelerator removed, for a language-independent compare.
wstring leadWord(wstring text) {
    text.erase(std::remove(text.begin(),text.end(),L'&'),text.end());
    const auto space=text.find_first_of(L" \t\u00a0");
    if (space!=wstring::npos) text.erase(space);
    return text;
}
struct PinScan {
    PinState byVerb=PinState::Unknown; // decided when a distinct Start verb is present (Windows 11)
    wstring word;                      // leading word of the Start pin/unpin item
    wstring text;                      // its full label, kept for the caption
};
// Windows 10 gives the same verb (PinToStartScreen) for pin and unpin; only the label
// differs. Windows 11 has a distinct unpin verb. Read the state from the verb when it is
// unambiguous, otherwise from the label. The unambiguous taskbar verbs reveal the current
// language's pin/unpin wording so the label test stays language-independent.
PinScan scanPins(IShellItem* item,wstring& pinWord,wstring& unpinWord) {
    PinScan scan;
    ComPtr<IContextMenu> context;
    if (FAILED(item->BindToHandler(nullptr,BHID_SFUIObject,IID_PPV_ARGS(&context)))) return scan;
    std::unique_ptr<std::remove_pointer_t<HMENU>,decltype(&DestroyMenu)> menu(CreatePopupMenu(),DestroyMenu);
    constexpr UINT first=1, last=0x7fff;
    if (!menu || FAILED(context->QueryContextMenu(menu.get(),0,first,last,CMF_NORMAL))) return scan;
    const int count=GetMenuItemCount(menu.get());
    for (int i=0;i<count;++i) {
        const UINT id=GetMenuItemID(menu.get(),i);
        if (id<first || id>last) continue;
        const auto verb=commandVerb(context.Get(),id-first);
        const auto text=start_actions::menuText(menu.get(),i);
        if (same(verb,L"taskbarpin")) { if (pinWord.empty() && !text.empty()) pinWord=leadWord(text); continue; }
        if (same(verb,L"taskbarunpin")) { if (unpinWord.empty() && !text.empty()) unpinWord=leadWord(text); continue; }
        const auto action=start_actions::fromVerb(verb);
        if (action==Action::None) continue;
        scan.text=text;
        scan.word=leadWord(text);
        if (action==Action::Unpin) scan.byVerb=PinState::Pinned;
    }
    return scan;
}
void shellPins(Snapshot& result, const ShellItems& entries, HANDLE cancel) {
    auto labels=copyCaptions();
    wstring pinWord,unpinWord;
    struct Pending { const App* app=nullptr; wstring word,text; };
    vector<Pending> ambiguous;
    for (const auto& app : result.catalog) {
        if (WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT) {
            result.error=N_(L"Reading canceled");
            return;
        }
        // Extra shortcuts and registered executables have no AppsFolder item.
        // Only a Shell unpin action is evidence that Windows pinned them.
        const auto entry=entries.find(app.id);
        ComPtr<IShellItem> item;
        if (entry!=entries.end()) item=entry->second;
        else if (app.link.empty() ||
                 FAILED(SHCreateItemFromParsingName(app.link.c_str(),nullptr,IID_PPV_ARGS(&item)))) continue;
        auto scan=scanPins(item.Get(),pinWord,unpinWord);
        if (scan.byVerb==PinState::Pinned) {
            labels.remember(Action::Unpin,scan.text);
            result.pinned.push_back(app);
        } else if (!scan.word.empty()) {
            ambiguous.push_back({&app,scan.word,scan.text});
        }
    }
    // Windows 10: the leading word tells a pinned item (unpin label) from an unpinned one.
    for (const auto& p : ambiguous) {
        if (!entries.count(p.app->id) && !same(p.word,unpinWord) && !same(p.word,pinWord)) continue;
        const bool pinned=(!unpinWord.empty() && same(p.word,unpinWord)) ||
                          (unpinWord.empty() && !pinWord.empty() && !same(p.word,pinWord));
        if (pinned) { labels.remember(Action::Unpin,p.text); result.pinned.push_back(*p.app); }
        else { labels.remember(Action::Pin,p.text); result.knownUnpinned.insert(p.app->id); }
    }
    keepCaptions(labels);
    if (result.pinned.empty() && result.knownUnpinned.empty())
        result.error=N_(L"Windows pins unavailable");
}
wstring appsPath(const App& a) { return L"shell:AppsFolder\\"+a.id; }
}
// Windows 10 keeps the place of each Start group (column, then height in the column) in its
// settings store, in an undocumented binary record: the name, then a pair of small integers.
// The export above does not carry it. All groups must be found by a unique name, else the
// groups keep their export order and the menu arranges them itself.
static void placeStartGroups(std::vector<StartGroup>& groups) {
    constexpr wchar_t Store[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\CloudStore\\Store\\Cache\\DefaultAccount";
    constexpr wchar_t Grid[]=L"$start.tilegrid$windows.data.curatedtilecollection.tilecollection";
    for (size_t i=0;i<groups.size();++i)
        for (size_t j=0;j<i;++j) if (groups[i].name==groups[j].name) return;
    HKEY store=nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,Store,0,KEY_READ,&store)!=ERROR_SUCCESS) return;
    wchar_t name[512]{};
    for (DWORD at=0;;++at) {
        DWORD length=ARRAYSIZE(name);
        if (RegEnumKeyExW(store,at,name,&length,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS) break;
        const std::wstring key=name;
        const size_t tail=ARRAYSIZE(Grid)-1;
        if (key.size()<tail || key.compare(key.size()-tail,tail,Grid)!=0) continue;
        DWORD size=0;
        const auto path=key+L"\\Current";
        if (RegGetValueW(store,path.c_str(),L"Data",RRF_RT_REG_BINARY,nullptr,nullptr,&size)!=ERROR_SUCCESS ||
            !size || size>16*1024*1024) continue;
        vector<BYTE> data(size);
        if (RegGetValueW(store,path.c_str(),L"Data",RRF_RT_REG_BINARY,nullptr,data.data(),&size)!=ERROR_SUCCESS) continue;
        data.resize(size);
        // One small unsigned value, then zigzag: 0, -1, 1, -2, 2...
        const auto number=[&](size_t& p,int& value) {
            unsigned raw=0;
            for (unsigned shift=0;shift<28;shift+=7) {
                if (p>=data.size()) return false;
                const BYTE b=data[p++];
                raw|=(b&0x7fU)<<shift;
                if (!(b&0x80U)) { value=(raw&1U)?-static_cast<int>(raw>>1U)-1:static_cast<int>(raw>>1U); return true; }
            }
            return false;
        };
        vector<std::pair<int,int>> places;
        for (const auto& group:groups) {
            if (group.name.empty() || group.name.size()>127) break;
            // Field 10, a text: its length and UTF-16 characters. Field 30, the place: fields 0 and 1.
            vector<BYTE> mark{0xD2,0x0A,static_cast<BYTE>(group.name.size())};
            for (const wchar_t c:group.name) { mark.push_back(static_cast<BYTE>(c&0xffU)); mark.push_back(static_cast<BYTE>(c>>8U)); }
            mark.push_back(0xCA); mark.push_back(0x1E);
            const auto found=std::search(data.begin(),data.end(),mark.begin(),mark.end());
            if (found==data.end() || std::search(found+1,data.end(),mark.begin(),mark.end())!=data.end()) break;
            size_t p=static_cast<size_t>(found-data.begin())+mark.size();
            int column=0,row=0;
            bool read=true;
            if (p<data.size() && data[p]==0x10) { ++p; read=number(p,column); }
            if (read && p<data.size() && data[p]==0x30) { ++p; read=number(p,row); }
            if (!read) break;
            if (p>=data.size() || data[p]!=0 || column<0 || column>63 || row<0) break;
            places.emplace_back(column,row);
        }
        if (places.size()!=groups.size()) continue;
        for (size_t i=0;i<groups.size();++i) { groups[i].column=places[i].first; groups[i].row=places[i].second; }
        std::stable_sort(groups.begin(),groups.end(),[](const StartGroup& a,const StartGroup& b){
            return a.column!=b.column ? a.column<b.column : a.row<b.row; });
        break;
    }
    RegCloseKey(store);
}
namespace {
// The tiles of a group, or of a folder when "folders" is false: a folder holds no folder.
vector<StartTile> startTiles(const winrt::Windows::Data::Xml::Dom::XmlElement& parent,const vector<App>& catalog,bool folders) {
    namespace dom = winrt::Windows::Data::Xml::Dom;
    const auto number=[](const winrt::hstring& text) { try { return std::stoi(std::wstring(text.c_str())); } catch (...) { return 0; } };
    vector<StartTile> result;
    for (auto child : parent.ChildNodes()) {
        auto el=child.try_as<dom::XmlElement>();
        if (!el) continue;
        const std::wstring tag=el.TagName().c_str();
        StartTile tile;
        if (same(tag,L"start:DesktopApplicationTile")) {
            const std::wstring lp=el.GetAttribute(L"DesktopApplicationLinkPath").c_str();
            const std::wstring did=el.GetAttribute(L"DesktopApplicationID").c_str();
            if (!lp.empty()) tile.app=resolveLink(expanded(lp),catalog);
            else if (!did.empty()) { for (const auto& a:catalog) if (same(a.id,did)) { tile.app=a; break; } }
        } else if (same(tag,L"start:Tile")) {
            const std::wstring aumid=el.GetAttribute(L"AppUserModelID").c_str();
            for (const auto& a:catalog) if (same(a.id,aumid)) { tile.app=a; break; }
        } else if (folders && same(tag,L"start:Folder")) {
            tile.name=el.GetAttribute(L"Name").c_str();
            tile.tiles=startTiles(el,catalog,false);
        } else continue;
        if (tile.app.id.empty() && tile.tiles.empty()) continue;
        tile.row=number(el.GetAttribute(L"Row"));
        tile.column=number(el.GetAttribute(L"Column"));
        // Size is the width then the height, in cells: "4x2" is a wide tile.
        const std::wstring size=el.GetAttribute(L"Size").c_str();
        if (swscanf_s(size.c_str(),L"%dx%d",&tile.width,&tile.height)!=2) tile.width=tile.height=2;
        result.push_back(std::move(tile));
    }
    return result;
}
}
std::vector<StartGroup> parseStartLayout(const wstring& xml,const vector<App>& catalog) {
    namespace dom = winrt::Windows::Data::Xml::Dom;
    std::vector<StartGroup> result;
    try {
        dom::XmlDocument doc;
        doc.LoadXml(winrt::hstring{xml});
        auto groups=doc.GetElementsByTagName(L"start:Group");
        for (uint32_t i=0;i<groups.Length();++i) {
            auto gel=groups.Item(i).try_as<dom::XmlElement>();
            if (!gel) continue;
            StartGroup sg;
            sg.name=gel.GetAttribute(L"Name").c_str();
            sg.tiles=startTiles(gel,catalog,true);
            if (!sg.tiles.empty()) result.push_back(std::move(sg));
        }
    } catch (...) { return {}; }
    return result;
}
// Both versions export the whole menu in one call. Parse into temporaries so a
// failed read cannot mix half a layout with the fallback Shell observations.
bool readStartPins(const wstring& text,Snapshot& result) {
    const auto first=text.find_first_not_of(L" \r\n\t");
    if (first==wstring::npos) return false;
    vector<App> pins;
    vector<StartGroup> groups;
    Ids seen;
    const auto add=[&](const App& app) {
        if (!app.id.empty() && seen.insert(app.id).second) pins.push_back(app);
    };
    if (text[first]==L'<') {
        groups=parseStartLayout(text,result.catalog);
        for (const auto& group:groups) for (const auto& tile:group.tiles) {
            add(tile.app);
            for (const auto& child:tile.tiles) add(child.app);
        }
    } else if (text[first]==L'{') {
        using namespace winrt::Windows::Data::Json;
        try {
            const auto list=JsonObject::Parse(winrt::hstring{text}).GetNamedArray(L"pinnedList");
            for (const auto& value:list) {
                const auto entry=value.GetObject();
                if (entry.HasKey(L"secondaryTile")) continue;
                wstring id;
                if (entry.HasKey(L"desktopAppLink")) {
                    const wstring link=entry.GetNamedString(L"desktopAppLink").c_str();
                    if (link.empty()) return false;
                    id=resolveLink(link,result.catalog).id;
                } else if (entry.HasKey(L"desktopAppId")) id=entry.GetNamedString(L"desktopAppId").c_str();
                else if (entry.HasKey(L"packagedAppId")) id=entry.GetNamedString(L"packagedAppId").c_str();
                else return false;
                if (id.empty()) return false;
                // Provisioned placeholders can be pinned before the app is installed.
                const auto found=std::find_if(result.catalog.begin(),result.catalog.end(),
                    [&](const App& app){return same(app.id,id);});
                if (found!=result.catalog.end()) add(*found);
            }
        } catch (const winrt::hresult_error&) {return false;}
    }
    if (pins.empty()) return false;
    Ids absent;
    for (const auto& app:result.catalog) if (!seen.count(app.id)) absent.insert(app.id);
    result.knownUnpinned=std::move(absent);
    result.pinned=std::move(pins);
    result.startGroups=std::move(groups);
    result.exported=true;
    return true;
}

namespace {
wstring exportLayout() {
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return {};
    const auto apartment=wil::scope_exit([]{RoUninitialize();});
    ComPtr<IStartLayoutCmdlet> cmd;
    if (FAILED(CoCreateInstance(CLSID_StartLayoutCmdlet,nullptr,CLSCTX_INPROC_SERVER,
            IID_IStartLayoutCmdlet,reinterpret_cast<void**>(cmd.GetAddressOf()))) || !cmd)
        return {};
    wchar_t tmp[MAX_PATH]{};
    const auto length=GetTempPathW(ARRAYSIZE(tmp),tmp);
    if (!length || length>=ARRAYSIZE(tmp)) return {};
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) return {};
    wchar_t gs[64]{}; StringFromGUID2(g,gs,ARRAYSIZE(gs));
    const std::wstring file=std::wstring(tmp)+L"TileinStart-layout-"+gs+L".xml";
    const auto cleanup=wil::scope_exit([&]{DeleteFileW(file.c_str());});
    if (FAILED(cmd->ExportStartLayout(file.c_str()))) return {};
    return readText(file);
}

// StartTileData can stop responding in a disconnected session. Overlap the
// export with enumeration. The worker owns its COM apartment and never uses
// the caller's handles or catalog, even if it outlives the refresh.
struct Export {
    wil::unique_event_nothrow done;
    wstring text;
};
std::shared_ptr<Export> beginExport() {
    try {
        auto job=std::make_shared<Export>();
        if (FAILED(job->done.create())) return {};
        std::thread([job] {
            try { job->text=exportLayout(); }
            catch (...) { OutputDebugStringW(L"Tile in Start: layout export failed.\n"); }
            job->done.SetEvent();
        }).detach();
        return job;
    } catch (const std::exception&) {return {};}
}
bool finishExport(std::shared_ptr<Export>& job,HANDLE cancel,ULONGLONG begin,Snapshot& result) {
    if (!job) return false;
    constexpr DWORD budget=8000; // Includes catalog enumeration, which runs concurrently.
    const auto elapsed=GetTickCount64()-begin;
    const auto remaining=elapsed<budget?budget-static_cast<DWORD>(elapsed):0U;
    HANDLE wake[]={cancel,job->done.get()};
    DWORD which=0;
    // When Start is unresponsive its context menus can hang too. Retain one
    // pending export for the next refresh instead of asking the Shell again.
    if (CoWaitForMultipleHandles(0,remaining,ARRAYSIZE(wake),wake,&which)!=S_OK || which!=1) {
        result.error=WaitForSingleObject(cancel,0)==WAIT_OBJECT_0 ?
            N_(L"Reading canceled") : N_(L"Windows pins unavailable");
        return false;
    }
    const auto completed=std::move(job);
    return readStartPins(completed->text,result);
}
}
// Pins are read inside this process. No other program is started.
Snapshot refresh(HANDLE cancel,CatalogReady publish) {
    Snapshot result;
    const auto begin=GetTickCount64();
    static thread_local std::shared_ptr<Export> job;
    if (!job) job=beginExport();
    ShellItems entries;
    ProgramTargets targets;
    Programs programs;
    try { result.catalog=enumerate(entries,targets,programs,cancel); }
    catch (...) { OutputDebugStringW(L"Tile in Start: AppsFolder enumeration failed.\n"); }
    try { collectPrograms(result.catalog,cancel,publish,targets,std::move(programs)); }
    catch (...) { OutputDebugStringW(L"Tile in Start: incomplete program catalog.\n"); }
    if (WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT) result.error=N_(L"Reading canceled");
    else if (!finishExport(job,cancel,begin,result)) {
        if (result.error.empty()) shellPins(result,entries,cancel);
    } else if (!result.startGroups.empty()) placeStartGroups(result.startGroups);
    result.elapsed=static_cast<DWORD>(GetTickCount64()-begin);
    return result;
}

// The menu is active only during TrackPopupMenu's nested message loop.
namespace {
struct ActivePopup {
    HMENU root{};
    IContextMenu3* handler{};
};
thread_local ActivePopup popup;

HRESULT selectInExplorer(const wstring& path) {
    PIDLIST_ABSOLUTE pidl=nullptr;
    auto hr=SHParseDisplayName(path.c_str(),nullptr,&pidl,0,nullptr);
    if (SUCCEEDED(hr)) {
        hr=SHOpenFolderAndSelectItems(pidl,0,nullptr,0);
        CoTaskMemFree(pidl);
    }
    return hr;
}

MenuChoice commandFailure(HWND parent,const App& app,HRESULT hr) {
    wchar_t code[16]{};
    swprintf_s(code,L"0x%08lX",static_cast<DWORD>(hr));
    const auto detail=app.name+L"  ·  "+code;
    const TASKDIALOG_BUTTON explorer{101,tr(L"Show in File Explorer")};
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize=sizeof(dialog);
    dialog.hwndParent=parent;
    dialog.dwFlags=TDF_USE_COMMAND_LINKS;
    dialog.dwCommonButtons=TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle=L"Tile in Start";
    dialog.pszMainInstruction=tr(L"Windows did not run this command.");
    dialog.pszContent=detail.c_str();
    dialog.cButtons=1;
    dialog.pButtons=&explorer;
    int choice=IDCANCEL;
    if (FAILED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr))) {
        MessageBoxW(parent,dialog.pszMainInstruction,detail.c_str(),MB_ICONWARNING);
    } else if (choice==explorer.nButtonID) {
        if ((!app.link.empty() && SUCCEEDED(selectInExplorer(app.link))) ||
            SUCCEEDED(selectInExplorer(appsPath(app)))) return MenuChoice::Invoked;
        MessageBoxW(parent,tr(L"Unable to select the app in File Explorer."),app.name.c_str(),MB_ICONWARNING);
    }
    return MenuChoice::Cancel;
}

bool filterStartActions(HMENU menu,IContextMenu* context) {
    auto labels=copyCaptions();
    const bool hasLocation=start_actions::filter(menu,labels,[context](UINT offset){return commandVerb(context,offset);});
    keepCaptions(labels);
    return hasLocation;
}
wstring fileLocation(const App& app,IShellItem* item) {
    if (!app.link.empty()) return expanded(app.link);
    if (app.id.compare(0,5,L"file:")==0) return app.id.substr(5);
    if (fs::path(app.id).is_absolute()) return app.id;
    PWSTR path=nullptr;
    if (item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)) && path) return owned(path);
    return {};
}
}
bool forwardProgramMenu(UINT message,WPARAM wp,LPARAM lp,LRESULT& result) {
    if (!popup.handler) return false;
    switch (message) {
    case WM_INITMENUPOPUP: {
        const auto hr=popup.handler->HandleMenuMsg2(message,wp,lp,&result);
        // The extension can populate nested submenus lazily.
        filterStartActions(popup.root,popup.handler);
        return hr==S_OK;
    }
    case WM_DRAWITEM: case WM_MEASUREITEM: case WM_MENUCHAR:
        return popup.handler->HandleMenuMsg2(message,wp,lp,&result)==S_OK;
    default:return false;
    }
}
MenuChoice programMenu(HWND parent,POINT pt,const App& app,MenuTarget target,bool notifications) {
    using namespace start_actions;
    ComPtr<IShellItem> item;
    auto hr=SHCreateItemFromParsingName(appsPath(app).c_str(),nullptr,IID_PPV_ARGS(&item));
    if (FAILED(hr) && !app.link.empty())
        hr=SHCreateItemFromParsingName(app.link.c_str(),nullptr,IID_PPV_ARGS(&item));
    ComPtr<IContextMenu> context;
    if (SUCCEEDED(hr)) hr=item->BindToHandler(nullptr,BHID_SFUIObject,IID_PPV_ARGS(&context));
    std::unique_ptr<std::remove_pointer_t<HMENU>,decltype(&DestroyMenu)> menu(CreatePopupMenu(),DestroyMenu);
    if (!menu) return MenuChoice::Cancel;
    if (SUCCEEDED(hr)) hr=context->QueryContextMenu(menu.get(),0,first,last,CMF_NORMAL);
    ComPtr<IContextMenu3> handler;
    bool hasLocation=false;
    if (SUCCEEDED(hr)) {
        hasLocation=filterStartActions(menu.get(),context.Get());
        context.As(&handler);
    } else {
        // Shell extensions can fail after partially populating the menu.
        menu.reset(CreatePopupMenu());
        if (!menu) return MenuChoice::Cancel;
        context.Reset();
    }
    wstring file;
    PCWSTR fallback=nullptr;
    if (target==MenuTarget::Tile && !hasLocation) {
        file=fileLocation(app,item.Get());
        fallback=file.empty()?tr(L"Show in Applications"):tr(locationText);
    }
    insert(menu.get(),copyCaptions(),target,fallback,notifications);
    popup={menu.get(),handler.Get()};
    const auto id=static_cast<UINT>(sidebar::trackPopup(menu.get(),TPM_RETURNCMD|TPM_RIGHTBUTTON,pt,parent));
    popup={};
    PostMessageW(parent,WM_NULL,0,0);
    const bool hasTile=target!=MenuTarget::UnpinnedApp;
    if (id==toggle) return hasTile?MenuChoice::UnpinTile:MenuChoice::PinTile;
    if (id==edit && hasTile) return MenuChoice::EditTile;
    if (id==start_actions::clear) return MenuChoice::ClearNotifications;
    if (id==location && fallback) {
        if ((!file.empty() && SUCCEEDED(selectInExplorer(file))) ||
            SUCCEEDED(selectInExplorer(appsPath(app)))) return MenuChoice::Invoked;
        MessageBoxW(parent,tr(L"Unable to select the app in File Explorer."),app.name.c_str(),MB_ICONWARNING);
        return MenuChoice::Cancel;
    }
    if (!context || id<first || id>last) return MenuChoice::Cancel;
    // Never dispatch a Start command, even from a late-bound Shell menu.
    if (fromVerb(commandVerb(context.Get(),id-first))!=Action::None) return MenuChoice::Cancel;
    CMINVOKECOMMANDINFOEX command{};
    command.cbSize=sizeof(command);
    command.fMask=CMIC_MASK_UNICODE|CMIC_MASK_PTINVOKE;
    command.hwnd=parent;
    command.lpVerb=MAKEINTRESOURCEA(id-first);
    command.lpVerbW=MAKEINTRESOURCEW(id-first);
    command.ptInvoke=pt;
    command.nShow=SW_SHOWNORMAL;
    hr=context->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&command));
    if (hr==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return MenuChoice::Cancel;
    return SUCCEEDED(hr)?MenuChoice::Invoked:commandFailure(parent,app,hr);
}

bool launch(const App& a) {
    if (isSetting(a)) return openSetting(a);
    if (isCommand(a)) return runCommand(a);
    SHELLEXECUTEINFOW se{sizeof(se)};
    se.fMask=SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
    se.nShow=SW_SHOWNORMAL;
    if (!a.link.empty() && GetFileAttributesW(a.link.c_str())!=INVALID_FILE_ATTRIBUTES) {
        se.lpFile=a.link.c_str();
        if (ShellExecuteExW(&se)) return true;
    }
    if (a.id.find(L'!')!=wstring::npos) {
        ComPtr<IApplicationActivationManager> manager;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,
                                       IID_PPV_ARGS(&manager)))) {
            CoAllowSetForegroundWindow(manager.Get(),nullptr);
            DWORD pid;
            if (SUCCEEDED(manager->ActivateApplication(a.id.c_str(),nullptr,AO_NONE,&pid))) return true;
        }
    }
    PIDLIST_ABSOLUTE pidl=nullptr;
    if (FAILED(SHParseDisplayName(appsPath(a).c_str(),nullptr,&pidl,0,nullptr))) return false;
    se.lpFile=nullptr;
    se.fMask|=SEE_MASK_INVOKEIDLIST;
    se.lpIDList=pidl;
    bool ok=ShellExecuteExW(&se)!=FALSE;
    CoTaskMemFree(pidl);
    return ok;
}

// Windows centres an icon that has no larger rendition inside the requested canvas and frames
// it. Returns the side of the real icon in that case, and 0 for an image that fills its canvas.
static int framedIconSide(HBITMAP image) {
    BITMAP bm{};
    if (!GetObjectW(image,sizeof(bm),&bm) || bm.bmWidth<=0 || bm.bmHeight<=0) return 0;
    const int w=bm.bmWidth,h=bm.bmHeight;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    vector<UINT> pixels(size_t(w)*size_t(h));
    const auto dc=GetDC(nullptr);
    const bool read=GetDIBits(dc,image,0,h,pixels.data(),&info,DIB_RGB_COLORS)==h;
    ReleaseDC(nullptr,dc);
    if (!read) return 0;
    int minx=w,miny=h,maxx=-1,maxy=-1;
    for (int y=0;y<h;++y) for (int x=0;x<w;++x) if ((pixels[size_t(y)*size_t(w)+size_t(x)]>>24U)>=128U) {
        minx=std::min(minx,x); maxx=std::max(maxx,x);
        miny=std::min(miny,y); maxy=std::max(maxy,y);
    }
    if (maxx<0) return 0;
    const int side=std::max(maxx-minx+1,maxy-miny+1);
    const bool centred=std::abs(minx+maxx+1-w)<=2 && std::abs(miny+maxy+1-h)<=2;
    return centred && side>=16 && side*4<=std::max(w,h)*3?side:0;
}
// Removes the transparent border around a small icon so its content can fill the tile. The
// threshold follows the icon's own strongest alpha, to drop a faint halo but keep anti-aliasing.
static Picture trimPadding(const Picture& src) {
    using namespace Gdiplus;
    if (!src) return src;
    const int W=static_cast<int>(src->GetWidth()),H=static_cast<int>(src->GetHeight());
    if (W<=0 || H<=0) return src;
    Rect bounds(0,0,W,H);
    BitmapData bd{};
    if (src->LockBits(&bounds,ImageLockModeRead,PixelFormat32bppARGB,&bd)!=Ok) return src;
    int peak=0;
    for (int y=0;y<H;++y) {
        const auto* row=static_cast<const BYTE*>(bd.Scan0)+size_t(y)*bd.Stride;
        for (int x=0;x<W;++x) peak=std::max(peak,int{row[size_t(x)*4+3]});
    }
    const int threshold=std::max(16,peak/2);
    int minx=W,miny=H,maxx=-1,maxy=-1;
    for (int y=0;y<H;++y) {
        const auto* row=static_cast<const BYTE*>(bd.Scan0)+size_t(y)*bd.Stride;
        for (int x=0;x<W;++x) if (row[size_t(x)*4+3]>=threshold) {
            if (x<minx) minx=x; if (x>maxx) maxx=x;
            if (y<miny) miny=y; if (y>maxy) maxy=y;
        }
    }
    src->UnlockBits(&bd);
    if (maxx<minx || maxy<miny) return src;
    const int cw=maxx-minx+1,ch=maxy-miny+1;
    if (cw>=W && ch>=H) return src;
    auto out=std::make_shared<Bitmap>(cw,ch,PixelFormat32bppPARGB);
    Graphics g(out.get());
    g.SetCompositingMode(CompositingModeSourceCopy);
    if (g.DrawImage(src.get(),Rect(0,0,cw,ch),minx,miny,cw,ch,UnitPixel)!=Ok) return src;
    return out;
}
// The background a packaged app declares for its tile, as 0xRRGGBB. Most declare none
// ("transparent") and sit on the tile as it is. Learnt once per app while loading its
// picture, off the interface thread, and only read when drawing.
static std::mutex platesMutex;
static std::map<wstring,int,Insensitive> plates; // -1: none.
static void learnPlate(const App& app) {
    {
        const std::lock_guard lock(platesMutex);
        if (plates.count(app.id)) return;
    }
    int plate=-1;
    try {
        namespace dom = winrt::Windows::Data::Xml::Dom;
        ComPtr<IShellItem2> item;
        wil::unique_cotaskmem_string root;
        PROPERTYKEY folder{},background{};
        const size_t bang=app.id.find(L'!');
        if (bang!=wstring::npos &&
            SUCCEEDED(SHCreateItemFromParsingName(appsPath(app).c_str(),nullptr,IID_PPV_ARGS(&item))) &&
            SUCCEEDED(PSGetPropertyKeyFromName(L"System.AppUserModel.PackageInstallPath",&folder)) &&
            SUCCEEDED(PSGetPropertyKeyFromName(L"System.Tile.Background",&background)) &&
            SUCCEEDED(item->GetString(folder,&root)) && root && *root.get()) {
            dom::XmlDocument doc;
            doc.LoadXml(winrt::hstring{readText((fs::path(root.get())/L"AppxManifest.xml").native())});
            const auto applications=doc.GetElementsByTagName(L"Application");
            for (uint32_t i=0;i<applications.Length() && plate<0;++i) {
                const auto application=applications.Item(i).try_as<dom::XmlElement>();
                if (!application || !same(application.GetAttribute(L"Id").c_str(),app.id.substr(bang+1))) continue;
                for (const auto& child:application.ChildNodes()) {
                    const auto visual=child.try_as<dom::XmlElement>();
                    if (!visual || winrt::unbox_value_or<winrt::hstring>(visual.LocalName(),L"")!=L"VisualElements") continue;
                    const wstring declared=visual.GetAttribute(L"BackgroundColor").c_str();
                    ULONG color=0; // The Shell resolves names such as "crimson": 0xAABBGGRR.
                    if (!declared.empty() && !same(declared,L"transparent") && SUCCEEDED(item->GetUInt32(background,&color)))
                        plate=static_cast<int>(((color&0xffU)<<16U)|(color&0xff00U)|((color>>16U)&0xffU));
                    break;
                }
                break;
            }
        }
    } catch (...) {}
    const std::lock_guard lock(platesMutex);
    plates.emplace(app.id,plate);
}
bool appPlate(const App& app,unsigned& color) {
    if (app.id.empty() || !app.link.empty()) return false;
    const std::lock_guard lock(platesMutex);
    const auto found=plates.find(app.id);
    if (found==plates.end() || found->second<0) return false;
    color=static_cast<unsigned>(found->second);
    return true;
}
// The largest picture a packaged app ships. A package names one file and provides it in
// several sizes. Windows documents two families: "targetsize" files, shown without tile
// padding (Logo.targetsize-256_altform-unplated.png), and tile logos by scale, with padding.
static wstring largestSize(const fs::path& named,bool tile) {
    const wstring stem=named.stem().native()+L".",extension=named.extension().native();
    wstring best;
    int score=0;
    std::error_code ec;
    for (fs::directory_iterator at(named.parent_path(),ec),end;!ec && at!=end;at.increment(ec)) {
        const wstring name=at->path().filename().native();
        if (name.size()+1<stem.size()+extension.size() ||
            CompareStringOrdinal(name.c_str(),static_cast<int>(stem.size()-1),stem.c_str(),static_cast<int>(stem.size()-1),TRUE)!=CSTR_EQUAL ||
            name[stem.size()-1]!=L'.' ||
            !same(at->path().extension().native(),extension)) continue;
        // Between the name and the extension: qualifiers separated by underscores.
        wstring rest=name.substr(stem.size()-1,name.size()-stem.size()+1-extension.size());
        int value=name.size()==stem.size()-1+extension.size()?44:0;
        bool usable=true,sized=false;
        for (size_t p=rest.empty()?wstring::npos:1;p!=wstring::npos;) {
            const size_t next=rest.find(L'_',p);
            const wstring part=rest.substr(p,next==wstring::npos?wstring::npos:next-p);
            p=next==wstring::npos?next:next+1;
            const size_t dash=part.find(L'-');
            const wstring key=part.substr(0,dash),what=dash==wstring::npos?wstring():part.substr(dash+1);
            if (same(key,L"targetsize")) { sized=true; value+=1000+2*_wtoi(what.c_str()); }
            else if (same(key,L"scale")) value+=_wtoi(what.c_str());
            else if (same(key,L"altform") && same(what,L"unplated")) ++value;
            else usable=false; // High contrast, light theme, other languages.
        }
        if (usable && sized!=tile && value>score) { score=value; best=at->path().native(); }
    }
    return best;
}
// The sizes may live in a companion resource package. Windows resolves the name across them
// for the current display.
static wstring companionSize(const wstring& package,wstring file) {
    std::replace(file.begin(),file.end(),L'\\',L'/');
    const wstring indirect=L"@{"+package+L"?ms-resource://"+package.substr(0,package.find(L'_'))+L"/Files/"+file+L"}";
    vector<wchar_t> resolved(32768);
    return SUCCEEDED(SHLoadIndirectString(indirect.c_str(),resolved.data(),static_cast<UINT>(resolved.size()),nullptr)) &&
           GetFileAttributesW(resolved.data())!=INVALID_FILE_ATTRIBUTES?wstring(resolved.data()):wstring();
}
static wstring packageLogo(const App& app,bool tile=false) {
    if (app.id.empty() || !app.link.empty()) return {};
    ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(appsPath(app).c_str(),nullptr,IID_PPV_ARGS(&item)))) return {};
    wil::unique_cotaskmem_string root,logo;
    PROPERTYKEY folder{},file{};
    if (FAILED(PSGetPropertyKeyFromName(L"System.AppUserModel.PackageInstallPath",&folder)) ||
        FAILED(PSGetPropertyKeyFromName(tile?L"System.Tile.Square150x150LogoPath":L"System.Tile.SmallLogoPath",&file)) ||
        FAILED(item->GetString(folder,&root)) || !root || !*root.get() ||
        FAILED(item->GetString(file,&logo)) || !logo || !*logo.get()) return {};
    wstring best=largestSize(fs::path(root.get())/logo.get(),tile);
    if (best.empty() && tile) {
        PROPERTYKEY package{};
        wil::unique_cotaskmem_string full;
        if (SUCCEEDED(PSGetPropertyKeyFromName(L"System.AppUserModel.PackageFullName",&package)) &&
            SUCCEEDED(item->GetString(package,&full)) && full && *full.get()) {
            best=companionSize(full.get(),logo.get());
        }
    }
    return best;
}
// An icon file, or an icon inside an EXE or DLL, at its best size up to 256 pixels. The
// alpha comes from drawing on black and on white, which also suits icons that only have a mask.
static Picture iconPicture(const fs::path& file,int index) {
    using namespace Gdiplus;
    const auto data=iconic::loadIconData(file,index);
    const int side=static_cast<int>(std::clamp(std::max(data.width,data.height),16u,256u));
    const auto icon=iconic::previewIcon(data,side);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),side,-side,1,32,BI_RGB};
    const size_t count=size_t(side)*size_t(side);
    vector<UINT> drawn[2];
    const auto dc=CreateCompatibleDC(nullptr);
    for (int pass=0;dc && pass<2;++pass) {
        void* bits=nullptr;
        const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!dib) break;
        const auto old=SelectObject(dc,dib);
        const RECT all{0,0,side,side};
        FillRect(dc,&all,static_cast<HBRUSH>(GetStockObject(pass?WHITE_BRUSH:BLACK_BRUSH)));
        DrawIconEx(dc,0,0,icon.get(),side,side,0,nullptr,DI_NORMAL);
        GdiFlush();
        drawn[pass].assign(static_cast<const UINT*>(bits),static_cast<const UINT*>(bits)+count);
        SelectObject(dc,old);
        DeleteObject(dib);
    }
    if (dc) DeleteDC(dc);
    if (drawn[0].size()!=count || drawn[1].size()!=count) return {};
    auto bitmap=std::make_shared<Bitmap>(side,side,PixelFormat32bppPARGB);
    Rect bounds(0,0,side,side);
    BitmapData bits{};
    if (bitmap->LockBits(&bounds,ImageLockModeWrite,PixelFormat32bppPARGB,&bits)!=Ok) return {};
    for (int y=0;y<side;++y) {
        auto* row=reinterpret_cast<UINT*>(static_cast<BYTE*>(bits.Scan0)+size_t(y)*bits.Stride);
        for (int x=0;x<side;++x) {
            const UINT black=drawn[0][size_t(y)*size_t(side)+size_t(x)],white=drawn[1][size_t(y)*size_t(side)+size_t(x)];
            // On black the colour is already multiplied by alpha. White adds 255-alpha.
            const UINT alpha=255U-std::min(255U,((white>>16U)&255U)-std::min((white>>16U)&255U,(black>>16U)&255U));
            row[x]=(alpha<<24U)|(black&0xffffffU);
        }
    }
    return bitmap->UnlockBits(&bits)==Ok?bitmap:Picture{};
}
// The icon a shortcut shows: its own icon location, or its target.
bool nativeIcon(const App& app,wstring& file,int& index) {
    if (app.link.empty()) {
        file=packageLogo(app);
        index=0;
        return !file.empty();
    }
    if (same(PathFindExtensionW(app.link.c_str()),L".exe")) {
        file=app.link;
        index=0;
        return true;
    }
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persist)) || FAILED(persist->Load(app.link.c_str(),STGM_READ))) return false;
    vector<wchar_t> path(32768);
    int icon=0;
    if (FAILED(link->GetIconLocation(path.data(),static_cast<int>(path.size()),&icon)) || !path[0]) {
        icon=0;
        if (FAILED(link->GetPath(path.data(),static_cast<int>(path.size()),nullptr,SLGP_RAWPATH)) || !path[0]) return false;
    }
    file=expanded(path.data());
    index=icon;
    return true;
}
// A shortcut whose icon was replaced names an icon elsewhere than its target. The
// target is then what "default" means for it.
bool replacedIcon(const App& app,wstring& target) {
    if (app.link.empty() || !same(PathFindExtensionW(app.link.c_str()),L".lnk")) return false;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persist)) || FAILED(persist->Load(app.link.c_str(),STGM_READ))) return false;
    vector<wchar_t> icon(32768),path(32768);
    int index=0;
    if (FAILED(link->GetIconLocation(icon.data(),static_cast<int>(icon.size()),&index)) || !icon[0] ||
        FAILED(link->GetPath(path.data(),static_cast<int>(path.size()),nullptr,SLGP_RAWPATH)) || !path[0]) return false;
    target=expanded(path.data());
    return index!=0 || !same(expanded(icon.data()),target);
}
// A copy whose longest side has this many points at the most.
static Picture reduced(Gdiplus::Bitmap& source,double longest) {
    using namespace Gdiplus;
    if (source.GetLastStatus()!=Ok || !source.GetWidth() || !source.GetHeight()) return {};
    double ratio=std::min(1.0,longest/std::max(source.GetWidth(),source.GetHeight()));
    int w=std::max(1,(int)(source.GetWidth()*ratio)),h=std::max(1,(int)(source.GetHeight()*ratio));
    auto result=std::make_shared<Bitmap>(w,h,PixelFormat32bppPARGB);
    Graphics g(result.get());
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    return g.DrawImage(&source,0,0,w,h)==Ok?result:Picture{};
}
Picture picture(const std::string& file) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(file.data()),static_cast<UINT>(file.size())));
    if (!stream) return {};
    Gdiplus::Bitmap source(stream.Get());
    auto result=reduced(source,720);
    return result?result:drawing(file);
}
// The icon of a widget, in the package of its application.
static Picture widgetIcon(const wstring& id) {
    const auto logo=widgets::logo(id);
    if (!logo) return {};
    const auto named=logo->folder/logo->file;
    wstring file=GetFileAttributesW(named.c_str())==INVALID_FILE_ATTRIBUTES?largestSize(named,true):named.native();
    if (file.empty()) file=companionSize(logo->package,logo->file);
    if (file.empty()) return {};
    try {
        const auto bytes=iconic::readFile(file);
        return picture(std::string(bytes.begin(),bytes.end()));
    }
    catch (const std::exception&) {return {};}
}
Picture picture(const Tile& t,bool trim) {
    using namespace Gdiplus;
    if (t.image.empty() && (isSetting(t.app) || isCommand(t.app))) {
        // A Control Panel task has an icon, and a command that starts a program shows the icon of
        // that program. A page of Settings or an address is drawn from a glyph.
        wstring file=isCommand(t.app)?t.app.link:wstring{};
        int index=0;
        try { if (!file.empty() || settingIcon(t.app,file,index)) return iconPicture(file,index); }
        catch (...) {}
        return {};
    }
    if (!t.image.empty() && !iconic::imageFile(t.image)) {
        // Anything but a raster image holds icons: .ico, .exe, .dll.
        try { if (auto result=iconPicture(t.image,t.imageIndex)) return trim?trimPadding(result):result; }
        catch (...) {}
    }
    if (!t.image.empty()) {
        Bitmap source(t.image.c_str());
        if (auto result=reduced(source,t.app.id.empty()?1600:720)) return trim?trimPadding(result):result;
    }
    if (t.app.id.empty() || t.folder()) return {};
    if (t.widget()) {
        const auto icon=widgetIcon(t.app.id.substr(wcslen(widgetPrefix)));
        return trim?trimPadding(icon):icon;
    }
    if (t.image.empty() && t.app.link.empty()) {
        // A packaged app: its picture without padding, else its tile logo as Windows 10 shows it.
        learnPlate(t.app);
        for (const bool tile:{false,true}) {
            Tile logo;
            logo.image=packageLogo(t.app,tile);
            if (!logo.image.empty()) if (auto result=picture(logo,trim)) return result;
        }
    }
    ComPtr<IShellItemImageFactory> factory;
    // Any other file chosen as image shows the icon Windows gives it, such as a script.
    if ((t.image.empty() || FAILED(SHCreateItemFromParsingName(t.image.c_str(),nullptr,IID_PPV_ARGS(&factory)))) &&
        FAILED(SHCreateItemFromParsingName(appsPath(t.app).c_str(),nullptr,IID_PPV_ARGS(&factory))) &&
        (t.app.link.empty() || FAILED(SHCreateItemFromParsingName(t.app.link.c_str(),nullptr,IID_PPV_ARGS(&factory))))) return {};
    HBITMAP image=nullptr;
    // About twice the default display size, with a fallback for smaller providers.
    if (FAILED(factory->GetImage({128,128},SIIGBF_ICONONLY,&image)) &&
        FAILED(factory->GetImage({96,96},SIIGBF_ICONONLY,&image))) return {};
    // An icon without a large rendition comes back centred in a frame. Ask for its real
    // size instead, and keep the first answer if the margin turns out to be the artwork's own.
    if (const int side=framedIconSide(image)) {
        HBITMAP native=nullptr;
        if (SUCCEEDED(factory->GetImage({side,side},SIIGBF_ICONONLY,&native)) && native) {
            if (framedIconSide(native)) DeleteObject(native);
            else { DeleteObject(image); image=native; }
        }
    }
    BITMAP bm{};
    GetObjectW(image,sizeof(bm),&bm);
    int w=bm.bmWidth,h=bm.bmHeight;
    Picture result;
    if (w>0 && h>0) {
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
        vector<UINT> pixels(w*h);
        auto dc=GetDC(nullptr);
        if (GetDIBits(dc,image,0,h,pixels.data(),&info,DIB_RGB_COLORS)==h) {
            if (std::none_of(pixels.begin(),pixels.end(),[](UINT c){return c>>24;}))
                for (auto& pixel : pixels) pixel|=0xff000000;
            // A GDI+ clone can still reference the caller's scan buffer. Own the pixels
            // before the worker releases its temporary DIB and hands the icon to the UI.
            auto bitmap=std::make_shared<Bitmap>(w,h,PixelFormat32bppPARGB);
            Rect bounds(0,0,w,h);
            BitmapData bits{};
            // Shell icons carry straight alpha. Let GDI+ premultiply once on unlock,
            // before filtering the icon onto the tile background.
            if (bitmap->LockBits(&bounds,ImageLockModeWrite,PixelFormat32bppARGB,&bits)==Ok) {
                for (int row=0; row<h; ++row)
                    memcpy(static_cast<BYTE*>(bits.Scan0)+row*bits.Stride,pixels.data()+row*w,w*4);
                if (bitmap->UnlockBits(&bits)==Ok) result=std::move(bitmap);
            }
        }
        ReleaseDC(nullptr,dc);
    }
    DeleteObject(image);
    return trim?trimPadding(result):result;
}
}
