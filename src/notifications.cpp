#include "notifications.h"
#include <wil/resource.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <thread>

namespace tis::notifications {
namespace {
namespace native=winrt::Windows::UI::Notifications;
using native::Management::UserNotificationListener;
using Status=native::Management::UserNotificationListenerAccessStatus;
using winrt::Windows::Foundation::AsyncStatus;
constexpr DWORD longest=10000; // Milliseconds given to Windows to list the notifications.

struct Demand {
    bool texts=false;
    vector<std::uint32_t> removed;
};
HWND watcher=nullptr;
UINT notice=0;
std::thread worker;
bool running=false; // From the start of a reading until it is taken.
std::optional<Demand> next; // Asked for in the meantime.
Reading result; // Belongs to the thread until it has posted the message.
wil::unique_event_nothrow stopping;
// Keeps the objects of Windows alive from one reading to the next, whatever thread reads.
CO_MTA_USAGE_COOKIE apartment=nullptr;

wstring classValue(const wstring& key,PCWSTR value) {
    wchar_t text[1024]{};
    DWORD size=sizeof(text);
    return RegGetValueW(HKEY_CLASSES_ROOT,key.c_str(),value,RRF_RT_REG_SZ,nullptr,text,&size)==ERROR_SUCCESS?text:L"";
}
// The program that answers when the user clicks a notification of a classic application: its
// identifier is registered with the class that Windows creates then.
wstring activator(const wstring& id) {
    const auto type=classValue(L"AppUserModelId\\"+id,L"CustomActivator");
    if (type.empty()) return {};
    auto server=classValue(L"CLSID\\"+type+L"\\LocalServer32",nullptr);
    if (server.empty()) return classValue(L"CLSID\\"+type+L"\\InprocServer32",nullptr);
    PathRemoveArgsW(server.data());
    PathUnquoteSpacesW(server.data());
    return server.c_str(); // Shorter than the buffer.
}
// The words of a text on one line.
wstring oneLine(const wstring& text) {
    wstring line;
    for (const wchar_t c:text) {
        if (!iswspace(c)) line+=c;
        else if (!line.empty() && line.back()!=L' ') line+=L' ';
    }
    if (!line.empty() && line.back()==L' ') line.pop_back();
    return line;
}
// The first text of a notification is its title. The others follow each other.
void readTexts(const native::Notification& notification,Message& message) {
    const auto visual=notification.Visual();
    auto binding=visual.GetBinding(native::KnownNotificationBindings::ToastGeneric());
    if (!binding && visual.Bindings().Size()) binding=visual.Bindings().GetAt(0);
    if (!binding) return;
    bool first=true;
    for (const auto& element:binding.GetTextElements()) {
        const auto text=oneLine(wstring(element.Text()));
        if (std::exchange(first,false)) message.title=text;
        else if (!text.empty()) message.body+=(message.body.empty()?L"":L" ")+text;
    }
}
// False when the program ends first, or when Windows does not answer.
template<class Operation> bool finished(const Operation& operation) {
    const auto done=std::make_shared<wil::unique_event_nothrow>();
    if (FAILED(done->create(wil::EventOptions::ManualReset))) return false;
    operation.Completed([done](const auto&,AsyncStatus) {done->SetEvent();});
    const HANDLE events[]={done->get(),stopping.get()};
    if (WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,longest)==WAIT_OBJECT_0) return operation.Status()==AsyncStatus::Completed;
    operation.Cancel();
    return false;
}
Reading list(const Demand& demand) {
    Reading reading;
    const auto color=winrt::Windows::UI::ViewManagement::UISettings().GetColorValue(winrt::Windows::UI::ViewManagement::UIColorType::Accent);
    reading.accent=(static_cast<unsigned>(color.R)<<16u)|(static_cast<unsigned>(color.G)<<8u)|color.B;
    const auto listener=UserNotificationListener::Current();
    if (listener.GetAccessStatus()!=Status::Allowed) return reading;
    const auto removed=[&](std::uint32_t id) {return std::find(demand.removed.begin(),demand.removed.end(),id)!=demand.removed.end();};
    for (const auto id:demand.removed) {
        try {listener.RemoveNotification(id);}
        catch (const winrt::hresult_error&) {trace(L"notification-kept\t"+std::to_wstring(id));} // Most likely gone in the meantime.
    }
    const auto operation=listener.GetNotificationsAsync(native::NotificationKinds::Toast);
    if (!finished(operation)) return reading;
    std::map<wstring,Sender,Insensitive> senders;
    for (const auto& received:operation.GetResults()) {
        // One that cannot be read does not hide the others.
        try {
            Message message;
            message.id=received.Id();
            const auto app=received.AppInfo();
            if (!app || removed(message.id)) continue;
            message.time=received.CreationTime().time_since_epoch().count();
            if (demand.texts) readTexts(received.Notification(),message);
            const wstring id(app.AppUserModelId());
            auto& sender=senders[id];
            if (sender.messages.empty()) sender={id,wstring(app.DisplayInfo().DisplayName()),activator(id),{}};
            sender.messages.push_back(std::move(message));
        } catch (const winrt::hresult_error& error) {trace(L"notification-unread\t"+std::to_wstring(error.code()));}
    }
    for (auto& [id,sender]:senders) if (!sender.messages.empty()) reading.senders.push_back(std::move(sender));
    return reading;
}
}

vector<wstring> owners(const Sender& sender,const vector<Entry>& entries) {
    vector<wstring> found;
    const auto collect=[&](const auto& matches) {
        for (const auto& entry:entries) if (matches(entry)) found.push_back(entry.id);
        return !found.empty();
    };
    if (collect([&](const Entry& entry) {return same(entry.id,sender.id);})) return found;
    if (const fs::path program=sender.program;!program.empty()) {
        if (collect([&](const Entry& entry) {return same(entry.program,program.native());})) return found;
        // Another program of the same folder, such as a DLL. Its identifier then holds that of the application.
        if (collect([&](const Entry& entry) {
            return !entry.program.empty() && StrStrIW(sender.id.c_str(),entry.id.c_str()) &&
                   same(fs::path(entry.program).parent_path().native(),program.parent_path().native());
        })) return found;
    }
    collect([&](const Entry& entry) {return !sender.name.empty() && same(entry.name,sender.name);});
    return found;
}
void watch(HWND window,UINT message) {
    watcher=window;
    notice=message;
}
Access access() {
    try {
        switch (UserNotificationListener::Current().GetAccessStatus()) {
        case Status::Allowed: return Access::Allowed;
        case Status::Unspecified: return Access::Unasked;
        default: return Access::Blocked;
        }
    } catch (const winrt::hresult_error&) {return Access::Blocked;}
}
void request() {
    try {
        UserNotificationListener::Current().RequestAccessAsync().Completed([](const auto&,AsyncStatus) {PostMessageW(watcher,notice,1,0);});
    } catch (const winrt::hresult_error& error) {trace(L"notification-access\t"+std::to_wstring(error.code()));}
}
void openSettings() {
    if (access()==Access::Unasked) request();
    else ShellExecuteW(nullptr,L"open",L"ms-settings:privacy-notifications",nullptr,nullptr,SW_SHOWNORMAL);
}
void read(bool texts,vector<std::uint32_t> removed) {
    if (running) {
        if (!next) next.emplace();
        next->texts=texts;
        next->removed.insert(next->removed.end(),removed.begin(),removed.end());
        return;
    }
    if (!apartment && FAILED(CoIncrementMTAUsage(&apartment))) return;
    if (!stopping && FAILED(stopping.create(wil::EventOptions::ManualReset))) return;
    running=true;
    worker=std::thread([demand=Demand{texts,std::move(removed)}] {
        // Whatever Windows answers, the program goes on, without notifications.
        try {result=list(demand);}
        catch (...) {result={};}
        PostMessageW(watcher,notice,0,0);
    });
}
std::optional<Reading> take() {
    if (!running) return {};
    worker.join();
    running=false;
    auto reading=std::move(result);
    if (auto demand=std::exchange(next,{})) read(demand->texts,std::move(demand->removed));
    return reading;
}
void stop() {
    if (stopping) stopping.SetEvent();
    if (worker.joinable()) worker.join();
    if (apartment) CoDecrementMTAUsage(std::exchange(apartment,nullptr));
}
}
