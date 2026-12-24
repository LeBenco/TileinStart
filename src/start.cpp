#include "platform.h"
#include <uiautomation.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <mutex>
#include <atomic>

namespace tis {
namespace {
using Microsoft::WRL::ComPtr;
struct Target { HWND bar=nullptr; RECT button{}; };
Target current;
std::mutex guard;
std::thread lookup, listener;
HANDLE rescan, stopping, ready;
DWORD listenerId;
HWND menu;
bool down;
// Both callbacks run on the listener thread. Only track the Windows modifier.
DWORD heldWin=0;
bool soloWin=false;
std::atomic<bool> hooked{};
std::atomic<ULONGLONG> nativeUntil{};
Target target() {
    std::lock_guard lock(guard);
    return current;
}
bool explorer(HWND window) {
    DWORD pid;
    if (!window || !GetWindowThreadProcessId(window,&pid)) return false;
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!p) return false;
    wchar_t file[MAX_PATH]{}, dir[MAX_PATH]{};
    DWORD n=MAX_PATH;
    bool ok=QueryFullProcessImageNameW(p,0,file,&n) && GetWindowsDirectoryW(dir,MAX_PATH)
        && same(file,wstring(dir)+L"\\explorer.exe");
    CloseHandle(p);
    return ok;
}
using Cond=ComPtr<IUIAutomationCondition>;
Cond equals(IUIAutomation* u, PROPERTYID id, const wchar_t* value) {
    VARIANT v{};
    v.vt=VT_BSTR;
    v.bstrVal=SysAllocString(value);
    Cond result;
    u->CreatePropertyCondition(id,v,&result);
    VariantClear(&v);
    return result;
}
// Same selectors and rejection of ambiguous/off-screen results as Test-Start-Winver.ps1.
Target locate(IUIAutomation* u) {
    HWND bar=FindWindowW(L"Shell_TrayWnd",nullptr);
    ComPtr<IUIAutomationElement> root;
    RECT bounds;
    if (!explorer(bar) || FAILED(u->ElementFromHandle(bar,&root)) || !root ||
        FAILED(root->get_CurrentBoundingRectangle(&bounds))) return {};
    for (bool byId : {true,false}) {
        Cond selector;
        if (byId) selector=equals(u,UIA_AutomationIdPropertyId,L"StartButton");
        else {
            auto fr=equals(u,UIA_NamePropertyId,L"Démarrer"),en=equals(u,UIA_NamePropertyId,L"Start");
            Cond names,kind;
            VARIANT v{}; v.vt=VT_I4; v.lVal=UIA_ButtonControlTypeId;
            if (!fr || !en || FAILED(u->CreateOrCondition(fr.Get(),en.Get(),&names)) ||
                FAILED(u->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&kind)) ||
                FAILED(u->CreateAndCondition(kind.Get(),names.Get(),&selector))) return {};
        }
        ComPtr<IUIAutomationElementArray> matches;
        int n=0;
        if (!selector || FAILED(root->FindAll(TreeScope_Descendants,selector.Get(),&matches)) ||
            !matches || FAILED(matches->get_Length(&n))) continue;
        Target found;
        for (int i=0;i<n;++i) {
            ComPtr<IUIAutomationElement> e;
            RECT r,intersection;
            BOOL hidden;
            if (FAILED(matches->GetElement(i,&e)) || !e || FAILED(e->get_CurrentIsOffscreen(&hidden)) ||
                hidden || FAILED(e->get_CurrentBoundingRectangle(&r)) ||
                !IntersectRect(&intersection,&r,&bounds) || !EqualRect(&intersection,&r)) continue;
            if (found.bar && !EqualRect(&found.button,&r)) return {};
            found={bar,r};
        }
        if (found.bar) return found;
    }
    return {};
}
// A foreground application with higher integrity can prevent delivery of
// the Win key to our hook. Windows still announces the actual Start surface.
class LauncherEvents final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IAppVisibilityEvents> {
    HWND window;
public:
    explicit LauncherEvents(HWND owner) : window(owner) {}
    HRESULT STDMETHODCALLTYPE AppVisibilityOnMonitorChanged(HMONITOR,MONITOR_APP_VISIBILITY,
                                                            MONITOR_APP_VISIBILITY) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE LauncherVisibilityChange(BOOL visible) override {
        const auto now=GetTickCount64();
        if (!visible || now>=nativeUntil.load())
            PostMessageW(window,toggleMenu,visible!=FALSE,static_cast<LPARAM>(now));
        return S_OK;
    }
};
void discover() {
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return;
    ComPtr<IAppVisibility> visibility;
    DWORD cookie{};
    if (SUCCEEDED(CoCreateInstance(CLSID_AppVisibility,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&visibility)))) {
        auto events=Microsoft::WRL::Make<LauncherEvents>(menu);
        if (!events || FAILED(visibility->Advise(events.Get(),&cookie))) visibility.Reset();
    }
    ComPtr<IUIAutomation> u;
    if (SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&u)))) {
        HANDLE events[]{stopping,rescan};
        for (;;) {
            auto t=locate(u.Get());
            auto old=target();
            if (!old.bar || t.bar!=old.bar || !EqualRect(&old.button,&t.button)) {
                { std::lock_guard lock(guard); current=t; }
                PostMessageW(menu,hookStatus,hooked && t.bar,0);
            }
            // Explorer may move the centred group as running apps change.
            DWORD reason=WaitForMultipleObjects(2,events,FALSE,t.bar?30000:2000);
            if (reason==WAIT_OBJECT_0 || reason==WAIT_FAILED) break;
        }
    }
    u.Reset();
    if (visibility) visibility->Unadvise(cookie);
    visibility.Reset();
    CoUninitialize();
}
// The hooks run on a separate thread. Before consuming input, give the UI
// a bounded chance to respond. A timeout must not queue a delayed toggle.
bool menuResponds() {
    constexpr UINT timeoutMs=60;
    if (SendMessageTimeoutW(menu,WM_NULL,0,0,SMTO_BLOCK|SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,
                            timeoutMs,nullptr)) return true;
    // Keep the native fallback even if the UI recovers while Start opens.
    nativeUntil=GetTickCount64()+1500;
    return false;
}
void toggle() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    PostMessageW(menu,toggleMenu,static_cast<WPARAM>(now.QuadPart),0);
}
bool releaseWin(DWORD key) {
    // Explorer already saw Win down, so shortcuts work normally. On a solo tap,
    // pair an unassigned key with the release to cancel Explorer's Start action.
    constexpr WORD neutral=0xe8;
    INPUT input[3]{};
    for (auto& i : input) i.type=INPUT_KEYBOARD;
    input[0].ki.wVk=neutral;
    input[1].ki.wVk=neutral;
    input[1].ki.dwFlags=KEYEVENTF_KEYUP;
    input[2].ki.wVk=static_cast<WORD>(key);
    input[2].ki.dwFlags=KEYEVENTF_EXTENDEDKEY|KEYEVENTF_KEYUP;
    return SendInput(ARRAYSIZE(input),input,sizeof(INPUT))==ARRAYSIZE(input);
}
LRESULT CALLBACK keyboard(int code,WPARAM event,LPARAM data) {
    if (code==HC_ACTION) {
        const DWORD key=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data)->vkCode;
        const bool press=event==WM_KEYDOWN || event==WM_SYSKEYDOWN;
        if (key!=VK_LWIN && key!=VK_RWIN) {
            if (heldWin) soloWin=false;
        } else if (press) {
            if (!heldWin) {
                heldWin=key;
                soloWin=GetAsyncKeyState(VK_CONTROL)>=0 && GetAsyncKeyState(VK_MENU)>=0 &&
                        GetAsyncKeyState(VK_SHIFT)>=0 && GetAsyncKeyState(key==VK_LWIN?VK_RWIN:VK_LWIN)>=0;
            } else if (heldWin!=key) soloWin=false;
        } else if (key==heldWin) {
            const bool alone=soloWin;
            heldWin=0;
            soloWin=false;
            // Clear state before SendInput so its own release passes through.
            if (alone && menuResponds() && releaseWin(key)) {
                toggle();
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr,code,event,data);
}
LRESULT CALLBACK mouse(int code,WPARAM event,LPARAM data) {
    if (code==HC_ACTION) {
        POINT p=reinterpret_cast<MSLLHOOKSTRUCT*>(data)->pt;
        if (heldWin && event!=WM_MOUSEMOVE) soloWin=false;
        if (event==WM_MOUSEMOVE) {
            // Moving onto the taskbar schedules a check outside this latency-sensitive callback.
            static ULONGLONG last;
            auto now=GetTickCount64();
            if (now-last>1500) {
                auto t=target();
                RECT r;
                if (t.bar && GetWindowRect(t.bar,&r) && PtInRect(&r,p)) {
                    last=now; SetEvent(rescan);
                }
            }
        } else if (event==WM_LBUTTONDOWN || (event==WM_LBUTTONUP && down)) {
            auto t=target();
            bool hit=t.bar && PtInRect(&t.button,p) &&
                GetAncestor(WindowFromPhysicalPoint(p),GA_ROOT)==t.bar;
            if (event==WM_LBUTTONDOWN && hit && menuResponds()) { down=true; return 1; }
            if (event==WM_LBUTTONUP) {
                down=false;
                if (hit) toggle();
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr,code,event,data);
}
void listen() {
    MSG msg{};
    PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);
    listenerId=GetCurrentThreadId();
    auto hook=SetWindowsHookExW(WH_MOUSE_LL,mouse,GetModuleHandleW(nullptr),0);
    auto keys=SetWindowsHookExW(WH_KEYBOARD_LL,keyboard,GetModuleHandleW(nullptr),0);
    hooked=hook!=nullptr;
    PostMessageW(menu,hookStatus,keys!=nullptr,1);
    SetEvent(ready);
    if (!hook && !keys) return;
    while (GetMessageW(&msg,nullptr,0,0)>0) DispatchMessageW(&msg);
    if (keys) UnhookWindowsHookEx(keys);
    if (hook) UnhookWindowsHookEx(hook);
    hooked=false;
}
}
RECT startRect() { return target().button; }
void refreshButton() { if (rescan) SetEvent(rescan); }
void startListening(HWND hwnd) {
    menu=hwnd;
    nativeUntil=0;
    rescan=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    stopping=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    listener=std::thread(listen);
    WaitForSingleObject(ready,INFINITE);
    lookup=std::thread(discover);
}
void stopListening() {
    if (!listener.joinable()) return;
    SetEvent(stopping);
    PostThreadMessageW(listenerId,WM_QUIT,0,0);
    listener.join();
    lookup.join();
    CloseHandle(ready); CloseHandle(rescan); CloseHandle(stopping);
    ready=rescan=stopping=nullptr;
    current={};
    heldWin=0;
    soloWin=down=false;
}
}
