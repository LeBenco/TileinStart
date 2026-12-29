#include "app_paths.h"
#include <wil/resource.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <cstdint>

// A command typed in the search box, as the Run dialog of Windows accepts one: the address of
// a registered scheme ("ms-settings:"), a program found in the system folders or on the path,
// or registered by its name, with its arguments, or a file or a folder: Windows then opens the
// folder in the file manager and the file in the program that reads its kind. Recognising a
// command only reads the registry and the disks of this computer. It never starts anything and
// asks nothing of the network.
namespace tis {
namespace {
// The identifier says whether the command opens a terminal, so that drawing it reads nothing.
constexpr wchar_t Prefix[]=L"command:",Terminal[]=L"terminal:";
using Command=CommandLine;

wstring trimmed(const wstring& text) {
    const auto first=text.find_first_not_of(L" \t");
    if (first==wstring::npos) return {};
    return text.substr(first,text.find_last_not_of(L" \t")-first+1);
}
bool ending(const wstring& text,const wchar_t* tail) {
    const size_t length=wcslen(tail);
    return text.size()>=length && _wcsicmp(text.c_str()+text.size()-length,tail)==0;
}
// "ms-settings:display" has the scheme "ms-settings". A single letter is a drive.
wstring scheme(const wstring& text) {
    const auto colon=text.find(L':');
    if (colon==wstring::npos || colon<2) return {};
    for (size_t i=0;i<colon;++i) {
        const wchar_t c=text[i];
        const bool letter=(c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z');
        if (!letter && (!i || !((c>=L'0' && c<=L'9') || c==L'+' || c==L'-' || c==L'.'))) return {};
    }
    return text.substr(0,colon);
}
// An application registers for a scheme with a "URL Protocol" value under the key of that name.
bool registeredScheme(const wstring& name) {
    return RegGetValueW(HKEY_CLASSES_ROOT,name.c_str(),L"URL Protocol",RRF_RT_ANY,nullptr,nullptr,nullptr)==ERROR_SUCCESS;
}
// Where a path leads: a drive of this computer, a place on the network, or nowhere known.
enum class Place : std::uint8_t { Nowhere, Here, Network };
Place place(const wstring& path) {
    // "\\server" or "\\server\share\folder". Not the paths of devices, "\\?\" and "\\.\".
    if (path.size()>2 && path[0]==L'\\' && path[1]==L'\\') {
        const auto server=path.substr(2,path.find(L'\\',2)-2);
        const bool named=!server.empty() && server!=L"?" && server!=L"." && path.find_first_of(L"/:*?\"<>|")==wstring::npos;
        return named?Place::Network:Place::Nowhere;
    }
    const bool letter=path.size()>=3 && path[1]==L':' && (path[2]==L'\\' || path[2]==L'/') && ((path[0]>=L'a' && path[0]<=L'z') || (path[0]>=L'A' && path[0]<=L'Z'));
    if (!letter) return Place::Nowhere;
    const wchar_t root[]={path[0],L':',L'\\',0};
    const UINT type=GetDriveTypeW(root);
    if (type==DRIVE_REMOTE) return Place::Network;
    return type==DRIVE_FIXED || type==DRIVE_REMOVABLE || type==DRIVE_RAMDISK?Place::Here:Place::Nowhere;
}
// A path of this computer must exist. A path of the network is taken as typed: looking at it
// could make the search wait for a server. Windows says what is wrong when the command is run.
bool exists(const wstring& path) {
    const auto where=place(path);
    return where==Place::Network || (where==Place::Here && GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES);
}
// A program named without its folder: the system folders, then the path. Neither the folder of
// this program nor the current one, which SearchPath adds by default.
wstring onPath(const wstring& name) {
    wchar_t system[MAX_PATH]{},windows[MAX_PATH]{};
    GetSystemDirectoryW(system,ARRAYSIZE(system));
    GetWindowsDirectoryW(windows,ARRAYSIZE(windows));
    wstring folders=wstring(system)+L";"+windows;
    vector<wchar_t> path(32768);
    const DWORD length=GetEnvironmentVariableW(L"PATH",path.data(),static_cast<DWORD>(path.size()));
    if (length && length<path.size()) folders+=L";"+wstring(path.data(),length);
    wchar_t found[MAX_PATH]{};
    const auto search=[&](const wchar_t* extension) {
        const DWORD size=SearchPathW(folders.c_str(),name.c_str(),extension,ARRAYSIZE(found),found,nullptr);
        return size && size<ARRAYSIZE(found);
    };
    if (*PathFindExtensionW(name.c_str())) return search(nullptr)?found:wstring{};
    // The extensions Windows tries for a program typed without one.
    for (const auto extension:{L".com",L".exe",L".bat",L".cmd"}) if (search(extension)) return found;
    return {};
}
// Windows reads in the header of a program whether it runs in a console. A script always does.
bool console(const wstring& path) {
    if (ending(path,L".bat") || ending(path,L".cmd")) return true;
    if (!ending(path,L".exe") && !ending(path,L".com")) return false;
    // A program of the network is not read: it is taken for a program with a window.
    if (place(path)!=Place::Here) return false;
    const auto type=SHGetFileInfoW(path.c_str(),0,nullptr,0,SHGFI_EXETYPE);
    return type && !HIWORD(type);
}
constexpr wchar_t appPaths[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths";
wstring registeredPath(HKEY root,const wstring& key) {
    wchar_t path[1024]{};
    DWORD size=sizeof(path);
    if (RegGetValueW(root,key.c_str(),nullptr,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,
                     nullptr,path,&size)!=ERROR_SUCCESS) return {};
    PathUnquoteSpacesW(path);
    return path;
}
// An application can register the name that starts it, such as "chrome", wherever it is installed.
wstring registered(const wstring& name) {
    const auto key=wstring(appPaths)+L"\\"+name+(*PathFindExtensionW(name.c_str())?L"":L".exe");
    for (const HKEY root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}) {
        auto path=registeredPath(root,key);
        if (!path.empty()) return path;
    }
    return {};
}
bool resolve(const wstring& typed,Command& command) {
    const auto text=trimmed(typed);
    if (text.empty() || text.size()>2000) return false;
    const auto name=scheme(text);
    if (!name.empty()) {
        // An address. "shell:" is not a scheme of an application: the Shell reads it itself.
        if (same(name,L"shell")) {
            PIDLIST_ABSOLUTE item=nullptr;
            if (FAILED(SHParseDisplayName(text.c_str(),nullptr,&item,0,nullptr))) return false;
            CoTaskMemFree(item);
        } else if (!registeredScheme(name)) return false;
        command.file=text;
        return true;
    }
    vector<wchar_t> line(32768);
    const DWORD length=ExpandEnvironmentStringsW(text.c_str(),line.data(),static_cast<DWORD>(line.size()));
    if (!length || length>line.size()) return false;
    // A file or a folder, even with spaces and without quotes.
    {
        vector<wchar_t> whole(line);
        PathUnquoteSpacesW(whole.data());
        if (exists(whole.data())) {
            command.file=whole.data();
            if (ending(command.file,L".exe") && place(command.file)==Place::Here) command.program=command.file;
            command.terminal=console(command.file);
            return true;
        }
    }
    // A program, then its arguments.
    command.parameters=PathGetArgsW(line.data());
    PathRemoveArgsW(line.data());
    PathUnquoteSpacesW(line.data());
    const auto first=trimmed(line.data());
    if (first.empty()) return false;
    if (first.find_first_of(L"\\/:")!=wstring::npos) {
        if (!exists(first)) return false;
        command.file=first;
    } else {
        if (first.find_first_of(L"*?\"<>|")!=wstring::npos) return false;
        command.file=onPath(first);
        if (command.file.empty()) {
            // Windows starts a registered name as its registration asks: the name is passed as typed.
            command.program=registered(first);
            if (command.program.empty()) return false;
            command.file=first;
        }
    }
    if (command.program.empty() && ending(command.file,L".exe") && place(command.file)==Place::Here) command.program=command.file;
    command.terminal=console(command.program.empty()?command.file:command.program);
    return true;
}
}

vector<App> registeredPrograms(HANDLE cancel,HKEY user,HKEY machine) {
    vector<App> apps;
    Ids seen;
    for (const auto root:{user,machine}) {
        wil::unique_hkey paths;
        if (RegOpenKeyExW(root,appPaths,0,KEY_READ,paths.put())!=ERROR_SUCCESS) continue;
        for (DWORD i=0;WaitForSingleObject(cancel,0)==WAIT_TIMEOUT;++i) {
            wchar_t key[256]{};
            DWORD length=ARRAYSIZE(key);
            if (RegEnumKeyExW(paths.get(),i,key,&length,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS) break;
            if (length<=4 || !ending(key,L".exe") || seen.count(key)) continue;
            const auto path=registeredPath(paths.get(),key);
            // Exclude command lines, aliases for another executable and network paths.
            if (place(path)!=Place::Here || !same(PathFindFileNameW(path.c_str()),key)) continue;
            const auto attrs=GetFileAttributesW(path.c_str());
            constexpr DWORD skipped=DWORD{FILE_ATTRIBUTE_DIRECTORY}|DWORD{FILE_ATTRIBUTE_HIDDEN};
            if (attrs==INVALID_FILE_ATTRIBUTES || (attrs&skipped)) continue;
            seen.insert(key);
            apps.push_back({L"file:"+path,fs::path(path).stem().wstring(),path});
        }
    }
    return apps;
}

bool opensTerminal(const App& app) {return app.id.rfind(Terminal,0)==0;}
bool isCommand(const App& app) {return app.id.rfind(Prefix,0)==0 || opensTerminal(app);}
vector<App> findCommand(const wstring& query) {
    Command command;
    if (!resolve(query,command)) return {};
    const auto text=trimmed(query);
    return {App{(command.terminal?Terminal:Prefix)+text,text,ending(command.program,L".exe")?command.program:wstring{}}};
}
bool commandLine(const App& app,CommandLine& line) {
    if (!isCommand(app)) return false;
    line={};
    return resolve(app.id.substr(app.id.find(L':')+1),line);
}
bool runCommand(const App& app) {
    CommandLine line;
    wstring home;
    if (!commandLine(app,line)) return false;
    // As from the Run dialog, a program starts in the folder of the user.
    PWSTR profile=nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile,0,nullptr,&profile))) home=profile;
    CoTaskMemFree(profile);
    SHELLEXECUTEINFOW run{};
    run.cbSize=sizeof(run);
    run.fMask=SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
    run.lpFile=line.file.c_str();
    run.lpParameters=line.parameters.empty()?nullptr:line.parameters.c_str();
    run.lpDirectory=home.empty()?nullptr:home.c_str();
    run.nShow=SW_SHOWNORMAL;
    return ShellExecuteExW(&run)!=FALSE;
}
}
