#include "sidebar_menu.h"
#include "language.h"
#define SECURITY_WIN32
#include <security.h>
#include <wtsapi32.h>
#include <powrprof.h>
#include <shlobj.h>
#include <wuapi.h>
#include <wrl/client.h>
#include <oleacc.h>
#include <array>
#include <optional>

namespace tis::sidebar {

vector<Command> commands(Options options) {
    vector<Command> result;
    if (options.sleep) result.push_back(Command::sleep);
    if (options.hibernate) result.push_back(Command::hibernate);
    if (options.off) result.push_back(options.update?Command::updateOff:Command::off);
    if (options.restart) result.push_back(options.update?Command::updateRestart:Command::restart);
    return result;
}

DWORD shutdownFlags(Command command) {
    switch (command) {
    case Command::off: return SHUTDOWN_POWEROFF;
    case Command::restart: return SHUTDOWN_RESTART;
    case Command::updateOff: return SHUTDOWN_INSTALL_UPDATES|SHUTDOWN_POWEROFF;
    case Command::updateRestart: return SHUTDOWN_INSTALL_UPDATES|SHUTDOWN_RESTART;
    default: return 0;
    }
}

bool canHibernate(const SYSTEM_POWER_CAPABILITIES& capabilities) {
    // A reduced hibernation file supports Fast Startup only.
    return capabilities.SystemS4 && capabilities.HiberFilePresent &&
           capabilities.HiberFileType!=HIBERFILE_TYPE_REDUCED;
}

namespace {
std::optional<bool> setting(HKEY hive,PCWSTR path,PCWSTR name) {
    DWORD value{},size=sizeof(value);
    if (RegGetValueW(hive,path,name,RRF_RT_REG_DWORD,nullptr,&value,&size)!=ERROR_SUCCESS)
        return std::nullopt;
    return value!=0;
}
bool hidden(PCWSTR name) {
    constexpr auto path=L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Start";
    return setting(HKEY_LOCAL_MACHINE,path,name).value_or(false);
}
bool showOption(PCWSTR name,bool fallback) {
    constexpr auto policy=L"SOFTWARE\\Policies\\Microsoft\\Windows\\Explorer";
    constexpr auto flyout=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FlyoutMenuSettings";
    if (const auto forced=setting(HKEY_LOCAL_MACHINE,policy,name)) return *forced;
    return setting(HKEY_LOCAL_MACHINE,flyout,name).value_or(fallback);
}
bool keyExists(PCWSTR path) {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,path,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS) return false;
    RegCloseKey(key);
    return true;
}
bool updateRequired() {
    constexpr auto policy=L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU";
    if (setting(HKEY_LOCAL_MACHINE,policy,L"NoAUShutdownOption").value_or(false) ||
        setting(HKEY_CURRENT_USER,policy,L"NoAUShutdownOption").value_or(false)) return false;
    Microsoft::WRL::ComPtr<ISystemInformation> info;
    VARIANT_BOOL required=VARIANT_FALSE;
    if (SUCCEEDED(CoCreateInstance(__uuidof(SystemInformation),nullptr,CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&info))) &&
        SUCCEEDED(info->get_RebootRequired(&required)) && required==VARIANT_TRUE) return true;
    return keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired");
}
Options options() {
    if (SHRestricted(REST_NOCLOSE) || hidden(L"HidePowerButton")) return {false,false,false,false,false};
    Options result;
    SYSTEM_POWER_CAPABILITIES caps{};
    if (GetPwrCapabilities(&caps)) {
        result.sleep=(caps.SystemS1 || caps.SystemS2 || caps.SystemS3 || caps.AoAc) &&
                     !hidden(L"HideSleep") && showOption(L"ShowSleepOption",true);
        result.hibernate=canHibernate(caps) && !hidden(L"HideHibernate") &&
            showOption(L"ShowHibernateOption",false) &&
            setting(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Power",L"HibernateEnabled").value_or(true);
    }
    result.off=!hidden(L"HideShutDown");
    result.restart=!hidden(L"HideRestart");
    result.update=(result.off || result.restart) && updateRequired();
    return result;
}
vector<Command> accountActions() {
    constexpr auto system=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
    constexpr auto explorer=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer";
    constexpr auto policy=L"SOFTWARE\\Policies\\Microsoft\\Windows\\Explorer";
    vector<Command> actions;
    if (!hidden(L"HideChangeAccountSettings")) actions.push_back(Command::manage);
    // FlyoutMenuSettings is a display preference for Start, not a restriction.
    if (!hidden(L"HideLock") && setting(HKEY_LOCAL_MACHINE,policy,L"ShowLockOption").value_or(true) &&
        !setting(HKEY_LOCAL_MACHINE,system,L"DisableLockWorkstation").value_or(false) &&
        !setting(HKEY_CURRENT_USER,system,L"DisableLockWorkstation").value_or(false))
        actions.push_back(Command::lock);
    if (!hidden(L"HideSwitchAccount") &&
        !setting(HKEY_LOCAL_MACHINE,system,L"HideFastUserSwitching").value_or(false))
        actions.push_back(Command::switchUser);
    if (!hidden(L"HideSignOut") && !SHRestricted(REST_STARTMENULOGOFF) &&
        !setting(HKEY_CURRENT_USER,explorer,L"NoLogoff").value_or(false))
        actions.push_back(Command::signOut);
    return actions;
}
struct Label {
    UINT resource;
    PCWSTR fallback,icon;
};
Label label(Command command) {
    switch (command) {
    case Command::sleep: return {3019,N_(L"Sleep"),L"\xe708"};
    case Command::hibernate: return {3022,N_(L"Hibernate"),L"\xe823"};
    case Command::off: return {3013,N_(L"Shut down"),L"\xe7e8"};
    case Command::restart: return {3016,N_(L"Restart"),L"\xe777"};
    case Command::updateOff: return {3026,N_(L"Update and shut down"),L"\xe7e8"};
    case Command::updateRestart: return {3030,N_(L"Update and restart"),L"\xe777"};
    case Command::identity: return {0,N_(L"User"),L"\xe77b"};
    case Command::manage: return {0,N_(L"Manage my account"),L"\xe713"};
    case Command::lock: return {0,N_(L"Lock"),L"\xe72e"};
    case Command::switchUser: return {0,N_(L"Switch user"),L"\xe716"};
    case Command::signOut: return {0,N_(L"Sign out"),L"\xf3b1"};
    default: return {0,L"",L""};
    }
}
wstring readLabel(HMODULE module,Command command) {
    const auto item=label(command);
    wchar_t buffer[160]{};
    // Windows words these commands in its own language only.
    if (!module || !language::native() || !item.resource || !LoadStringW(module,item.resource,buffer,ARRAYSIZE(buffer)))
        return tr(item.fallback);
    wstring text=buffer;
    text.erase(std::remove(text.begin(),text.end(),L'&'),text.end());
    return text.empty() || text.find(L'%')!=wstring::npos?tr(item.fallback):text;
}
using Module=std::unique_ptr<std::remove_pointer_t<HMODULE>,decltype(&FreeLibrary)>;
Module resources() {
    return {LoadLibraryExW(L"authui.dll",nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_SEARCH_SYSTEM32),
            FreeLibrary};
}
template<class T> using GdiObject=std::unique_ptr<std::remove_pointer_t<T>,decltype(&DeleteObject)>;
using Popup=std::unique_ptr<std::remove_pointer_t<HMENU>,decltype(&DestroyMenu)>;
struct Row {
    Command command=Command::cancel;
    wstring text;
    MSAAMENUINFO accessible{};
};
struct Identity {
    wstring name,login;
};
Identity currentUser() {
    wchar_t buffer[512]{};
    ULONG length=ARRAYSIZE(buffer);
    Identity user;
    if (GetUserNameExW(NameDisplay,buffer,&length)) user.name=buffer;
    length=ARRAYSIZE(buffer);
    if (GetUserNameExW(NameSamCompatible,buffer,&length)) user.login=buffer;
    if (user.name.empty()) {
        DWORD count=ARRAYSIZE(buffer);
        user.name=GetUserNameW(buffer,&count)?buffer:tr(label(Command::identity).fallback);
    }
    if (user.login==user.name) user.login.clear();
    return user;
}
struct Style {
    int dpi=96;
    COLORREF background{},hover{},foreground{};
    GdiObject<HFONT> text{nullptr,DeleteObject},icons{nullptr,DeleteObject};
    int px(int value) const {return MulDiv(value,dpi,96);}
};
GdiObject<HFONT> font(int dpi,int height,PCWSTR preferred,PCWSTR fallback) {
    const auto face=Gdiplus::FontFamily(preferred).GetLastStatus()==Gdiplus::Ok?preferred:fallback;
    return {CreateFontW(-MulDiv(height,dpi,96),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face),DeleteObject};
}
Style theme(HWND owner) {
    const auto dpi=static_cast<int>(GetDpiForWindow(owner));
    return {dpi,RGB(44,44,44),RGB(62,62,62),RGB(255,255,255),
            font(dpi,14,L"Segoe UI Variable Text",L"Segoe UI"),
            font(dpi,16,L"Segoe Fluent Icons",L"Segoe MDL2 Assets")};
}
bool highContrast() {
    HIGHCONTRASTW contrast{};
    contrast.cbSize=sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) &&
           (contrast.dwFlags&HCF_HIGHCONTRASTON)!=0;
}

// Keep native Shell drawing, including dynamically populated submenus. These
// optional UxTheme exports have no SDK contract. Ordinal 135 changed in 1903.
template<class T> T lookupFunction(HMODULE module,LPCSTR name) {
    if (!module) return nullptr;
    const auto address=reinterpret_cast<void*>(GetProcAddress(module,name));
    return reinterpret_cast<T>(address);
}
struct NativeMenuTheme {
    using SetMode=int(WINAPI*)(int);
    using Flush=void(WINAPI*)();
    Module library{nullptr,FreeLibrary};
    SetMode setMode{};
    Flush flush{};

    NativeMenuTheme() {
        const auto version=lookupFunction<LONG(WINAPI*)(OSVERSIONINFOW*)>(
            GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion");
        OSVERSIONINFOW os{};
        os.dwOSVersionInfoSize=sizeof(os);
        if (!version || version(&os)!=0 || os.dwMajorVersion!=10 || os.dwBuildNumber<18362) return;
        library.reset(LoadLibraryExW(L"uxtheme.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32));
        setMode=lookupFunction<SetMode>(library.get(),MAKEINTRESOURCEA(135));
        flush=lookupFunction<Flush>(library.get(),MAKEINTRESOURCEA(136));
    }
};
struct Menu {
    Style style{};
    std::array<Row,5> rows{};
    Identity user{};
    int width=0;
    bool pending=false;

    const Row* lookup(ULONG_PTR data) const {
        const auto it=std::find_if(rows.begin(),rows.end(),[data](const Row& row) {
            return data==reinterpret_cast<ULONG_PTR>(&row.accessible);
        });
        return it==rows.end()?nullptr:&*it;
    }
    void draw(const Row& row,const DRAWITEMSTRUCT& item) const {
        const auto dc=item.hDC;
        const int saved=SaveDC(dc);
        if (!saved) return;
        auto rect=item.rcItem;
        const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,style.background);
        FillRect(dc,&rect,brush);
        SelectObject(dc,brush);
        SelectObject(dc,GetStockObject(NULL_PEN));
        const bool header=row.command==Command::identity;
        constexpr UINT disabledFlags=ODS_DISABLED|ODS_GRAYED;
        const bool disabled=(item.itemState&disabledFlags)!=0;
        if (!header && !disabled && (item.itemState&ODS_SELECTED)) {
            SetDCBrushColor(dc,style.hover);
            InflateRect(&rect,-style.px(4),-style.px(2));
            const int diameter=style.px(8);
            RoundRect(dc,rect.left,rect.top,rect.right,rect.bottom,diameter,diameter);
        }
        SetBkMode(dc,TRANSPARENT);
        constexpr auto muted=RGB(194,194,194);
        SetTextColor(dc,disabled && !header?muted:style.foreground);
        rect=item.rcItem;
        rect.left+=style.px(12);
        rect.right=rect.left+style.px(24);
        SelectObject(dc,style.icons.get());
        constexpr UINT format=DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX;
        DrawTextW(dc,label(row.command).icon,-1,&rect,format|DT_CENTER);
        if (pending && (row.command==Command::restart || row.command==Command::updateRestart ||
                        row.command==Command::updateOff)) {
            const int y=rect.top+style.px(7);
            SetDCBrushColor(dc,RGB(244,158,46));
            Ellipse(dc,rect.right-style.px(6),y,rect.right+style.px(1),y+style.px(7));
        }
        rect.left=rect.right+style.px(8);
        rect.right=item.rcItem.right-style.px(12);
        SelectObject(dc,style.text.get());
        if (header) {
            if (!user.login.empty()) {
                rect.bottom=item.rcItem.top+style.px(32);
                rect.top=item.rcItem.top+style.px(9);
            }
            DrawTextW(dc,user.name.c_str(),-1,&rect,format|DT_END_ELLIPSIS);
            SetTextColor(dc,muted);
            if (!user.login.empty()) {
                rect.top=rect.bottom;
                rect.bottom=item.rcItem.bottom-style.px(10);
                DrawTextW(dc,user.login.c_str(),-1,&rect,format|DT_END_ELLIPSIS);
            }
            rect=item.rcItem;
            InflateRect(&rect,-style.px(12),0);
            rect.top=rect.bottom-style.px(1);
            SetDCBrushColor(dc,style.hover);
            FillRect(dc,&rect,brush);
        } else DrawTextW(dc,row.text.c_str(),-1,&rect,format);
        RestoreDC(dc,saved);
    }
};
// TrackPopupMenuEx dispatches measure/draw synchronously on the owner thread.
thread_local Menu* active=nullptr;

class ShutdownPrivilege {
    std::unique_ptr<void,decltype(&CloseHandle)> token{nullptr,CloseHandle};
    TOKEN_PRIVILEGES previous{};
public:
    DWORD enable() {
        HANDLE handle{};
        if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_ADJUST_PRIVILEGES,&handle))
            return GetLastError();
        token.reset(handle);
        TOKEN_PRIVILEGES request{};
        request.PrivilegeCount=1;
        if (!LookupPrivilegeValueW(nullptr,SE_SHUTDOWN_NAME,&request.Privileges[0].Luid)) return GetLastError();
        request.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
        DWORD bytes{};
        if (!AdjustTokenPrivileges(handle,FALSE,&request,sizeof(previous),&previous,&bytes)) return GetLastError();
        return GetLastError(); // Also reports ERROR_NOT_ALL_ASSIGNED on nominal success.
    }
    ~ShutdownPrivilege() {
        if (previous.PrivilegeCount) AdjustTokenPrivileges(token.get(),FALSE,&previous,0,nullptr,nullptr);
    }
};
}

bool tracking() { return active!=nullptr; }
int trackPopup(HMENU menu,UINT flags,POINT anchor,HWND owner) {
    static const NativeMenuTheme native;
    const auto show=[&] {return TrackPopupMenuEx(menu,flags,anchor.x,anchor.y,owner,nullptr);};
    if (!native.setMode || !native.flush || highContrast()) return show();
    // The preference belongs to this process. Restore it before executing a
    // command, which can open a standard dialog or call a Shell extension.
    constexpr int forceDark=2;
    const int previous=native.setMode(forceDark);
    native.flush();
    const int selected=show();
    native.setMode(previous);
    native.flush();
    return selected;
}
void measure(HWND,MEASUREITEMSTRUCT* item) {
    if (!active || item->CtlType!=ODT_MENU) return;
    const auto* row=active->lookup(item->itemData);
    if (!row) return;
    item->itemWidth=active->width;
    item->itemHeight=active->style.px(row->command==Command::identity?64:38);
}
void draw(HWND,const DRAWITEMSTRUCT* item) {
    if (!active || item->CtlType!=ODT_MENU) return;
    if (const auto* row=active->lookup(item->itemData)) active->draw(*row,*item);
}

static Command popupMenu(HWND owner,POINT anchor,const vector<Command>& actions,bool pending) {
    if (active) return Command::cancel;
    Menu menu{theme(owner)};
    if (actions.empty() || actions.size()>menu.rows.size()) return Command::cancel;
    menu.pending=pending;
    const bool account=actions.front()==Command::identity;
    const auto module=account?Module{nullptr,FreeLibrary}:resources();
    GdiObject<HBRUSH> background(CreateSolidBrush(menu.style.background),DeleteObject);
    Popup popup(CreatePopupMenu(),DestroyMenu);
    if (!popup) return Command::cancel;
    MENUINFO info{};
    info.cbSize=sizeof(info);
    info.fMask=MIM_BACKGROUND|MIM_STYLE;
    info.dwStyle=MNS_NOCHECK;
    info.hbrBack=background.get();
    const bool custom=!highContrast() && menu.style.text && menu.style.icons &&
                      background && SetMenuInfo(popup.get(),&info);
    for (size_t i=0;i<actions.size();++i) {
        auto& row=menu.rows[i];
        row.command=actions[i];
        if (row.command==Command::identity) {
            menu.user=currentUser();
            row.text=menu.user.name;
            if (!menu.user.login.empty()) row.text+=L" · "+menu.user.login;
        } else row.text=readLabel(module.get(),row.command);
        row.accessible={MSAA_MENU_SIG,static_cast<DWORD>(row.text.size()),row.text.data()};
        MENUITEMINFOW item{};
        item.cbSize=sizeof(item);
        item.fMask=MIIM_ID|MIIM_FTYPE|MIIM_STRING|MIIM_DATA;
        if (row.command==Command::identity ||
            (row.command==Command::switchUser && GetSystemMetrics(SM_REMOTESESSION))) {
            item.fMask|=MIIM_STATE;
            item.fState=MFS_DISABLED;
        }
        item.wID=static_cast<UINT>(row.command);
        item.fType=custom?MFT_OWNERDRAW:MFT_STRING;
        item.dwTypeData=row.text.data();
        item.dwItemData=reinterpret_cast<ULONG_PTR>(&row.accessible);
        if (!InsertMenuItemW(popup.get(),static_cast<UINT>(i),TRUE,&item)) return Command::cancel;
    }
    if (custom) {
        const auto dc=GetDC(owner);
        if (!dc) return Command::cancel;
        const auto old=SelectObject(dc,menu.style.text.get());
        auto includeText=[&](const wstring& text) {
            SIZE size{};
            GetTextExtentPoint32W(dc,text.c_str(),static_cast<int>(text.size()),&size);
            menu.width=std::max(menu.width,static_cast<int>(size.cx)+menu.style.px(64));
        };
        for (const auto& row:menu.rows) {
            if (row.command==Command::identity) {
                includeText(menu.user.name);
                includeText(menu.user.login);
                menu.width=std::clamp(menu.width,menu.style.px(224),menu.style.px(360));
            } else includeText(row.text);
        }
        SelectObject(dc,old);
        ReleaseDC(owner,dc);
    }
    active=custom?&menu:nullptr;
    const auto selected=trackPopup(popup.get(),
        TPM_LEFTALIGN|TPM_BOTTOMALIGN|TPM_RETURNCMD|TPM_NONOTIFY,anchor,owner);
    active=nullptr;
    PostMessageW(owner,WM_NULL,0,0);
    const auto match=std::find_if(actions.begin(),actions.end(),[selected](Command command) {
        return command!=Command::identity && static_cast<int>(command)==selected;
    });
    return match==actions.end()?Command::cancel:*match;
}

Command trackPower(HWND owner,POINT anchor) {
    const auto config=options();
    const auto actions=commands(config);
    if (actions.empty()) {
        MessageBoxW(owner,tr(L"No power commands are available for this account."),
                    L"Tile in Start",MB_ICONINFORMATION);
        return Command::cancel;
    }
    // CBS alone may indicate a component change unrelated to Windows Update.
    const bool pending=config.update ||
        keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending");
    return popupMenu(owner,anchor,actions,pending);
}

Command trackAccount(HWND owner,POINT anchor) {
    auto actions=accountActions();
    actions.insert(actions.begin(),Command::identity);
    return popupMenu(owner,anchor,actions,false);
}

static DWORD executeAccount(Command command) {
    const auto actions=accountActions();
    if (std::find(actions.begin(),actions.end(),command)==actions.end()) return ERROR_ACCESS_DISABLED_BY_POLICY;
    switch (command) {
    case Command::manage: {
        SHELLEXECUTEINFOW open{};
        open.cbSize=sizeof(open);
        open.fMask=SEE_MASK_FLAG_NO_UI;
        open.lpFile=L"ms-settings:yourinfo";
        open.nShow=SW_SHOWNORMAL;
        if (ShellExecuteExW(&open)) return ERROR_SUCCESS;
        break;
    }
    case Command::lock:
        if (LockWorkStation()) return ERROR_SUCCESS;
        break;
    case Command::switchUser:
        // Disconnecting an RDP client would not present the local user chooser.
        if (GetSystemMetrics(SM_REMOTESESSION)) return ERROR_NOT_SUPPORTED;
        if (WTSDisconnectSession(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,FALSE)) return ERROR_SUCCESS;
        break;
    case Command::signOut:
        if (ExitWindowsEx(EWX_LOGOFF,0)) return ERROR_SUCCESS;
        break;
    default: return ERROR_INVALID_PARAMETER;
    }
    const auto error=GetLastError();
    return error?error:ERROR_GEN_FAILURE;
}

DWORD execute(Command command) {
    if (command==Command::cancel) return ERROR_SUCCESS;
    if (command==Command::identity) return ERROR_INVALID_PARAMETER;
    if (command==Command::manage || command==Command::lock || command==Command::switchUser ||
        command==Command::signOut) return executeAccount(command);
    const auto actions=commands(options());
    if (std::find(actions.begin(),actions.end(),command)==actions.end()) return ERROR_ACCESS_DISABLED_BY_POLICY;
    ShutdownPrivilege privilege;
    if (const auto error=privilege.enable()) return error;
    if (command==Command::sleep || command==Command::hibernate) {
        if (SetSuspendState(command==Command::hibernate,FALSE,FALSE)) return ERROR_SUCCESS;
        const auto error=GetLastError();
        return error?error:ERROR_GEN_FAILURE;
    }
    const auto flags=shutdownFlags(command);
    if (!flags) return ERROR_INVALID_PARAMETER;
    const DWORD reason=(flags&SHUTDOWN_INSTALL_UPDATES)?
        SHTDN_REASON_MAJOR_OPERATINGSYSTEM|SHTDN_REASON_MINOR_UPGRADE|SHTDN_REASON_FLAG_PLANNED:
        SHTDN_REASON_MAJOR_OTHER|SHTDN_REASON_MINOR_OTHER;
    return InitiateShutdownW(nullptr,nullptr,0,flags,reason);
}

}
