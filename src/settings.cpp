#include "platform.h"
#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <set>

// Windows describes every setting its own search offers in one catalogue: a page of the
// Settings application or a Control Panel task, with a name and keywords given as string
// resources. This reads that catalogue, so the list and its language always match the system.
namespace tis {
namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t Prefix[]=L"setting:";
constexpr wchar_t SettingsApp[]=L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
// Who opens a classic entry: a command line, or a Control Panel item by its canonical name.
constexpr wchar_t CommandHost[]=L"{12B1697E-D3A0-4DBC-B568-CCF64A3F934D}";
constexpr wchar_t ControlHost[]=L"{7E0522FC-1AC4-41CA-AFD0-3610417A9C41}";
std::shared_ptr<const vector<Setting>> catalogue;

// "@file.dll,-12" or "@{package?ms-resource://…}" names a text in the language of Windows.
wstring resource(const wstring& value) {
    if (value.empty() || value[0]!=L'@') return value;
    vector<wchar_t> text(4096);
    return SUCCEEDED(SHLoadIndirectString(value.c_str(),text.data(),static_cast<UINT>(text.size()),nullptr))?text.data():wstring{};
}
// Keywords come as several references in a row: "@@a.dll,-1@b.dll,-2".
wstring keywordList(const wstring& value) {
    if (value.find(L'@')==wstring::npos) return value;
    wstring all;
    for (size_t at=0;at<value.size();) {
        at=value.find_first_not_of(L'@',at);
        if (at==wstring::npos) break;
        const size_t end=std::min(value.find(L'@',at),value.size());
        all+=resource(L"@"+value.substr(at,end-at))+L";";
        at=end;
    }
    return all;
}
vector<wstring> split(const wstring& text,wchar_t separator) {
    vector<wstring> parts;
    for (size_t at=0;at<=text.size();) {
        const size_t end=std::min(text.find(separator,at),text.size());
        parts.push_back(text.substr(at,end-at));
        at=end+1;
    }
    return parts;
}
// A registry value as text, whatever its type among the two the catalogue compares.
bool registryText(HKEY key,const wstring& name,wstring& text) {
    DWORD type=0,size=0;
    if (RegGetValueW(key,nullptr,name.c_str(),RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ|RRF_RT_REG_DWORD|RRF_NOEXPAND,&type,nullptr,&size)!=ERROR_SUCCESS)
        return false;
    vector<BYTE> data(size+sizeof(wchar_t));
    if (RegGetValueW(key,nullptr,name.c_str(),RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ|RRF_RT_REG_DWORD|RRF_NOEXPAND,&type,data.data(),&size)!=ERROR_SUCCESS)
        return false;
    if (type==REG_DWORD) {
        DWORD number=0;
        memcpy(&number,data.data(),sizeof(number));
        text=std::to_wstring(number);
    } else text=reinterpret_cast<const wchar_t*>(data.data());
    return true;
}
// A setting may depend on the computer: "shcond://v1#Name;negated;field;value;…". Only the
// simple conditions are understood. An entry with any other one stays hidden, rather than
// being offered where it does not apply.
bool applies(const wstring& condition) {
    if (condition.empty()) return true;
    constexpr wchar_t scheme[]=L"shcond://v1#";
    if (condition.rfind(scheme,0)!=0) return false;
    const auto part=split(condition.substr(ARRAYSIZE(scheme)-1),L';');
    if (part.size()<2) return false;
    const auto field=[&part](PCWSTR name) {
        for (size_t i=2;i+1<part.size();i+=2) if (part[i]==name) return part[i+1];
        return wstring{};
    };
    bool met=false;
    if (part[0]==L"IsServer") met=IsOS(OS_ANYSERVER)!=FALSE;
    else if (part[0]==L"RegkeyExists" || part[0]==L"RegvalExists" || part[0]==L"RegvalEquals") {
        const auto path=field(L"Regkey");
        const size_t slash=path.find(L'\\');
        const auto hive=path.substr(0,slash);
        const HKEY root=hive==L"HKEY_LOCAL_MACHINE"?HKEY_LOCAL_MACHINE:hive==L"HKEY_CURRENT_USER"?HKEY_CURRENT_USER:
                        hive==L"HKEY_CLASSES_ROOT"?HKEY_CLASSES_ROOT:nullptr;
        HKEY key=nullptr;
        if (!root || slash==wstring::npos || RegOpenKeyExW(root,path.c_str()+slash+1,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)
            met=false;
        else {
            wstring found;
            auto expected=field(L"RegvalExpected");
            expected.erase(std::remove(expected.begin(),expected.end(),L'"'),expected.end());
            if (part[0]==L"RegkeyExists") met=true;
            else if (part[0]==L"RegvalExists") met=RegQueryValueExW(key,field(L"Regval").c_str(),nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;
            else met=registryText(key,field(L"Regval"),found) && same(found,expected);
            RegCloseKey(key);
        }
    } else return false;
    return met!=(part[1]==L"1");
}
// Where a word of the text starts with the part, ignoring case and accents. Names and
// keywords are sentences: a match inside a word, "date" in "update", would only add noise.
int find(const wstring& text,const wstring& part) {
    for (int from=0;from<static_cast<int>(text.size());) {
        const int found=FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE|NORM_IGNORENONSPACE,
            text.c_str()+from,static_cast<int>(text.size())-from,part.c_str(),static_cast<int>(part.size()),nullptr,nullptr,nullptr,0);
        if (found<0) break;
        if (from+found==0 || !IsCharAlphaNumericW(text[static_cast<size_t>(from+found)-1])) return from+found;
        from+=found+1;
    }
    return -1;
}
std::optional<Setting> known(const App& app) {
    if (!isSetting(app)) return {};
    const auto all=std::atomic_load(&catalogue);
    if (!all) return {};
    const auto found=std::find_if(all->begin(),all->end(),[&app](const Setting& item) {return item.app.id==app.id;});
    if (found==all->end()) return {};
    return *found;
}
}

bool isSetting(const App& app) {return app.id.rfind(Prefix,0)==0;}

vector<Setting> parseSettings(const wstring& xml) {
    namespace dom = winrt::Windows::Data::Xml::Dom;
    vector<Setting> result;
    dom::XmlDocument document;
    document.LoadXml(winrt::hstring{xml});
    std::set<wstring,Insensitive> seen;
    for (const auto& node:document.GetElementsByTagName(L"SearchableContent")) {
        const auto read=[&node](PCWSTR path) {
            const auto found=node.SelectSingleNode(path);
            return found?wstring(found.InnerText().c_str()):wstring{};
        };
        const auto file=read(L"Filename"),link=read(L"ApplicationInformation/DeepLink"),host=read(L"SettingIdentity/HostID");
        const auto page=read(L"SettingIdentity/PageID");
        if (file.empty() || !applies(read(L"SettingIdentity/Condition"))) continue;
        Setting item;
        item.app.id=Prefix+file;
        if (link.empty() && host.empty()) {
            if (page.empty()) continue;
            item.page=true;
            item.open=L"page="+page;
            const auto target=read(L"SettingIdentity/SettingID");
            if (!target.empty()) item.open+=L"&target="+target;
            // Windows 10 and 11 each install one icon font. Other glyphs come from font files
            // of the Settings application, which nothing else can use.
            const auto family=read(L"ApplicationInformation/FontFamily");
            if ((same(family,L"Segoe MDL2 Assets") || same(family,L"Segoe Fluent Icons")) &&
                read(L"ApplicationInformation/FontFilePath").empty()) {
                item.glyph=read(L"ApplicationInformation/Glyph");
                item.font=family;
            }
        } else if (same(host,CommandHost) && !link.empty()) {
            item.open=expanded(link);
        } else if (same(host,ControlHost) && !link.empty()) {
            // "Microsoft.Sound\2": the item, then the page it opens on.
            const size_t slash=link.find(L'\\');
            item.open=L"\""+expanded(L"%SystemRoot%\\System32\\control.exe")+L"\" /name "+link.substr(0,slash);
            if (slash!=wstring::npos && slash+1<link.size()) item.open+=L" /page "+link.substr(slash+1);
        } else continue; // Other hosts, such as Windows Security, open in ways this does not know.
        item.icon=read(L"ApplicationInformation/Icon");
        item.app.name=resource(read(L"SettingInformation/Description"));
        // The same name can describe several controls of one page. One line is enough.
        if (item.app.name.empty() || !seen.insert(item.app.name+L"\n"+page).second) continue;
        item.keywords=keywordList(read(L"SettingInformation/HighKeywords"));
        result.push_back(std::move(item));
    }
    return result;
}
void publishSettings(vector<Setting> settings) {
    std::atomic_store(&catalogue,std::shared_ptr<const vector<Setting>>(std::make_shared<vector<Setting>>(std::move(settings))));
}
void loadSettings() {
    const fs::path folder=expanded(L"%SystemRoot%\\ImmersiveControlPanel\\Settings");
    std::error_code ec;
    for (fs::directory_iterator at(folder,ec),end;!ec && at!=end;at.increment(ec)) {
        const auto name=at->path().filename().native();
        if (name.rfind(L"AllSystemSettings_",0)!=0 || !same(at->path().extension().native(),L".xml")) continue;
        publishSettings(parseSettings(readText(at->path())));
        return;
    }
}
vector<App> findSettings(const wstring& query) {
    const auto all=std::atomic_load(&catalogue);
    const auto first=query.find_first_not_of(L" \t");
    if (!all || first==wstring::npos) return {};
    const auto phrase=query.substr(first,query.find_last_not_of(L" \t")-first+1);
    // Shorter than this, nearly every setting has a keyword that matches.
    if (phrase.size()<3) return {};
    const auto words=split(phrase,L' ');
    struct Match {const Setting* item;int rank;};
    vector<Match> matches;
    for (const auto& item:*all) {
        const int position=find(item.app.name,phrase);
        int rank=position==0?0:position>0?1:2;
        if (position<0) for (const auto& word:words) {
            if (word.empty() || find(item.app.name,word)>=0) continue;
            if (find(item.keywords,word)<0) {rank=-1;break;}
            rank=3;
        }
        if (rank>=0) matches.push_back({&item,rank});
    }
    // At equal rank a whole page comes before one of its controls, and a short name, which
    // says something general, before a long one.
    std::sort(matches.begin(),matches.end(),[](const Match& a,const Match& b) {
        if (a.rank!=b.rank) return a.rank<b.rank;
        const bool first=a.item->open.find(L"&target=")==wstring::npos,second=b.item->open.find(L"&target=")==wstring::npos;
        if (first!=second) return first;
        if (a.item->app.name.size()!=b.item->app.name.size()) return a.item->app.name.size()<b.item->app.name.size();
        if (same(a.item->app.name,b.item->app.name)) return Insensitive{}(a.item->app.id,b.item->app.id);
        return Insensitive{}(a.item->app.name,b.item->app.name);
    });
    // A common word matches hundreds of keywords. The best ones are enough: the query narrows the rest.
    if (matches.size()>24) matches.resize(24);
    vector<App> results;
    results.reserve(matches.size());
    for (const auto& match:matches) results.push_back(match.item->app);
    return results;
}
wstring settingCommand(const App& app,bool& page) {
    const auto item=known(app);
    if (!item) return {};
    page=item->page;
    return item->open;
}
bool openSetting(const App& app) {
    bool page=false;
    auto command=settingCommand(app,page);
    if (command.empty()) return false;
    if (page) {
        ComPtr<IApplicationActivationManager> manager;
        if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&manager)))) return false;
        CoAllowSetForegroundWindow(manager.Get(),nullptr);
        DWORD process=0;
        return SUCCEEDED(manager->ActivateApplication(SettingsApp,command.c_str(),AO_NONE,&process));
    }
    STARTUPINFOW start{sizeof(start)};
    PROCESS_INFORMATION started{};
    if (!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&started)) return false;
    CloseHandle(started.hThread);
    CloseHandle(started.hProcess);
    return true;
}
wstring settingGlyph(const App& app,wstring& font) {
    const auto item=known(app);
    if (!item || !item->icon.empty()) return {};
    // Pages with a font of their own, and tasks without an icon, get the gear of Settings.
    font=item->glyph.empty()?L"Segoe MDL2 Assets":item->font;
    return item->glyph.empty()?wstring(L"\xE713"):item->glyph;
}
bool settingIcon(const App& app,wstring& file,int& index) {
    const auto item=known(app);
    if (!item || item->icon.empty()) return false;
    const size_t comma=item->icon.rfind(L',');
    file=expanded(item->icon.substr(0,comma));
    index=comma==wstring::npos?0:_wtoi(item->icon.c_str()+comma+1);
    return true;
}
}
