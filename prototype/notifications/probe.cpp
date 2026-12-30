// Can Tile in Start read the notifications of the other applications, and tell which tile each
// of them belongs to? This program asks Windows for the access, lists the notifications when it
// starts and before it ends, and looks each application up among the entries of the Start menu the
// way the menu does (enumerate in src\shell.cpp).
//
//   probe.exe --out=<file> --seconds=<n> [--toast] [--subscribe]
//
// With --subscribe it also lists them each time Windows says that they changed. On Windows 11 build
// 26300.10251 that subscription, from a package, crashes the notification service of Windows.
//
// The texts of a notification are written only when they start with "TisProbe": the others belong
// to the user of the machine.
#include <windows.h>
#include <unknwn.h>
#include <appmodel.h>
#include <propkey.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace winrt;
using namespace winrt::Windows::UI::Notifications;
using namespace winrt::Windows::UI::Notifications::Management;
using std::wstring;
using Received=winrt::Windows::UI::Notifications::UserNotification; // The Shell headers have a class of the same name.

namespace {
constexpr UINT changedMessage=WM_APP;
constexpr UINT_PTR endTimer=1,closeTimer=2;
std::ofstream journal;
HWND window=nullptr;
UserNotificationListener listener{nullptr};
bool sendsToast=false,subscribes=false;

struct Insensitive {
    bool operator()(const wstring& a,const wstring& b) const {return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;}
};
struct Entry {wstring name,program;};
std::map<wstring,Entry,Insensitive> entries; // The entries of the Start menu, by identifier.
bool same(const wstring& a,const wstring& b) {return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;}

// One line: the time, then what happened.
void say(const wstring& text) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t time[16]{};
    swprintf_s(time,L"%02u:%02u:%02u.%03u",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    journal<<to_string(wstring(time)+L"\t"+text)<<std::endl;
}
wstring failure(const hresult_error& e) {
    wchar_t code[16]{};
    swprintf_s(code,L"0x%08X",static_cast<unsigned>(e.code()));
    return wstring(L"failed ")+code+L" "+e.message().c_str();
}
const wchar_t* text(UserNotificationListenerAccessStatus status) {
    switch (status) {
        case UserNotificationListenerAccessStatus::Allowed: return L"allowed";
        case UserNotificationListenerAccessStatus::Denied: return L"denied";
        default: return L"unspecified";
    }
}
void readEntries() {
    com_ptr<IShellItem> folder;
    com_ptr<IEnumShellItems> items;
    check_hresult(SHGetKnownFolderItem(FOLDERID_AppsFolder,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(folder.put())));
    check_hresult(folder->BindToHandler(nullptr,BHID_EnumItems,IID_PPV_ARGS(items.put())));
    for (com_ptr<IShellItem> item;items->Next(1,item.put(),nullptr)==S_OK;item=nullptr) {
        const auto properties=item.try_as<IShellItem2>();
        PWSTR id=nullptr,name=nullptr,program=nullptr;
        if (properties && SUCCEEDED(properties->GetString(PKEY_AppUserModel_ID,&id)) && SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY,&name))) {
            const bool classic=SUCCEEDED(properties->GetString(PKEY_Link_TargetParsingPath,&program));
            entries.emplace(id,Entry{name,classic?program:L""});
        }
        CoTaskMemFree(id);
        CoTaskMemFree(name);
        CoTaskMemFree(program);
    }
}
wstring classValue(const wstring& key,const wchar_t* value) {
    wchar_t text[1024]{};
    DWORD size=sizeof(text);
    return RegGetValueW(HKEY_CLASSES_ROOT,key.c_str(),value,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,text,&size)==ERROR_SUCCESS?text:L"";
}
// The program that answers when the user clicks a notification of a classic application: the
// identifier is registered with the class that Windows creates then.
wstring activator(const wstring& id) {
    const auto type=classValue(L"AppUserModelId\\"+id,L"CustomActivator");
    if (type.empty()) return {};
    auto server=classValue(L"CLSID\\"+type+L"\\LocalServer32",nullptr);
    if (server.empty()) return classValue(L"CLSID\\"+type+L"\\InprocServer32",nullptr);
    PathRemoveArgsW(server.data());
    PathUnquoteSpacesW(server.data());
    return server.c_str();
}
// The entry of the Start menu that a notification belongs to, and what told it.
wstring tileOf(const wstring& id,const wstring& name) {
    if (const auto entry=entries.find(id);entry!=entries.end()) return L"same identifier: "+entry->second.name;
    if (const std::filesystem::path server=activator(id);!server.empty()) {
        // The same program, or another one of its folder: then the identifier must hold that of the entry.
        for (const auto& [other,entry]:entries) if (same(entry.program,server.native())) return L"same program: "+other;
        for (const auto& [other,entry]:entries)
            if (!entry.program.empty() && same(std::filesystem::path(entry.program).parent_path().native(),server.parent_path().native()) && id.find(other)!=wstring::npos) return L"same folder: "+other;
    }
    for (const auto& [other,entry]:entries) if (!name.empty() && same(entry.name,name)) return L"same name only: "+other;
    return L"none";
}
wstring describe(const Received& notification) {
    wstring id,name,words;
    try {
        if (const auto app=notification.AppInfo()) {
            id=app.AppUserModelId();
            name=app.DisplayInfo().DisplayName();
        } else id=L"(no application)";
    } catch (const hresult_error& e) {id+=L"("+failure(e)+L")";}
    try {
        if (const auto binding=notification.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric()))
            for (const auto& element:binding.GetTextElements()) words+=(words.empty()?L"":L" | ")+wstring(element.Text());
        else words=L"(no generic text)";
    } catch (const hresult_error& e) {words=L"("+failure(e)+L")";}
    if (words.rfind(L"TisProbe",0)!=0 && words.rfind(L"(",0)!=0) words=L"(text of the user, not written)";
    return L"   #"+std::to_wstring(notification.Id())+L"\tapp="+id+L"\tname="+name+L"\ttile="+tileOf(id,name)+L"\ttext="+words;
}
fire_and_forget list(const wchar_t* why) {
    try {
        LARGE_INTEGER frequency{},start{},end{},read{};
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        const auto found=co_await listener.GetNotificationsAsync(NotificationKinds::Toast);
        QueryPerformanceCounter(&end);
        std::vector<wstring> lines;
        for (const auto& notification:found) lines.push_back(describe(notification));
        QueryPerformanceCounter(&read);
        const auto microseconds=[&](const LARGE_INTEGER& from,const LARGE_INTEGER& to) {return std::to_wstring((to.QuadPart-from.QuadPart)*1000000/frequency.QuadPart)+L" us";};
        say(L"list ("+wstring(why)+L"): "+std::to_wstring(found.Size())+L", waited "+microseconds(start,end)+L", then read in "+microseconds(end,read));
        for (const auto& one:lines) say(one);
    } catch (const hresult_error& e) {say(L"list ("+wstring(why)+L") "+failure(e));}
}
fire_and_forget run() {
    try {
        listener=UserNotificationListener::Current();
        say(wstring(L"access before the request: ")+text(listener.GetAccessStatus()));
        const auto status=co_await listener.RequestAccessAsync();
        say(wstring(L"access after the request: ")+text(status));
    } catch (const hresult_error& e) {say(L"access "+failure(e));}
    if (!listener) co_return;
    if (subscribes) try {
        // Raised on a thread of its own: the window lists the notifications again on this one.
        listener.NotificationChanged([](const auto&,const UserNotificationChangedEventArgs& change) {
            PostMessageW(window,changedMessage,static_cast<WPARAM>(change.ChangeKind()),static_cast<LPARAM>(change.UserNotificationId()));
        });
        say(L"event: subscribed");
    } catch (const hresult_error& e) {say(L"event "+failure(e));}
    list(L"start");
    if (sendsToast) try {
        winrt::Windows::Data::Xml::Dom::XmlDocument xml;
        xml.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text>TisProbe packaged</text><text>from the package itself</text></binding></visual></toast>");
        ToastNotificationManager::CreateToastNotifier().Show(ToastNotification(xml));
        say(L"sent: a notification of the package itself");
    } catch (const hresult_error& e) {say(L"sent "+failure(e));}
    say(L"ready");
}
LRESULT CALLBACK procedure(HWND w,UINT message,WPARAM a,LPARAM b) {
    switch (message) {
        case changedMessage:
            say(wstring(L"event: ")+(static_cast<UserNotificationChangedKind>(a)==UserNotificationChangedKind::Added?L"added #":L"removed #")+std::to_wstring(static_cast<unsigned>(b)));
            list(L"event");
            return 0;
        case WM_TIMER:
            KillTimer(w,a);
            if (a==closeTimer) DestroyWindow(w);
            else {list(L"end");SetTimer(w,closeTimer,1000,nullptr);}
            return 0;
        case WM_DESTROY: PostQuitMessage(0);return 0;
        default: return DefWindowProcW(w,message,a,b);
    }
}
wstring option(const wstring& line,const wstring& name) {
    const auto at=line.find(name);
    if (at==wstring::npos) return {};
    const auto from=at+name.size();
    return line.substr(from,line.find(L' ',from)-from);
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR arguments,int) {
    init_apartment(apartment_type::single_threaded);
    const wstring line=arguments;
    const auto seconds=option(line,L"--seconds=");
    journal.open(option(line,L"--out="),std::ios::binary);
    if (!journal || seconds.empty()) return 1;
    sendsToast=line.find(L"--toast")!=wstring::npos;
    subscribes=line.find(L"--subscribe")!=wstring::npos;
    wchar_t package[PACKAGE_FULL_NAME_MAX_LENGTH+1]{};
    UINT32 length=ARRAYSIZE(package);
    say(L"package: "+(GetCurrentPackageFullName(&length,package)==ERROR_SUCCESS?wstring(package):wstring(L"none")));
    try {readEntries();} catch (const hresult_error& e) {say(L"Start entries "+failure(e));}
    say(L"Start entries: "+std::to_wstring(entries.size()));

    WNDCLASSW type{};
    type.hInstance=instance;
    type.lpfnWndProc=procedure;
    type.lpszClassName=L"TileinStart.NotificationProbe";
    type.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    type.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
    RegisterClassW(&type);
    window=CreateWindowExW(0,type.lpszClassName,L"Tile in Start notification probe",WS_OVERLAPPEDWINDOW,60,60,460,160,nullptr,nullptr,instance,nullptr);
    if (!window) return 2;
    ShowWindow(window,SW_SHOWNORMAL);
    SetTimer(window,endTimer,static_cast<UINT>(std::stoul(seconds))*1000,nullptr);
    run();
    for (MSG message;GetMessageW(&message,nullptr,0,0)>0;) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    say(L"end");
    return 0;
}
