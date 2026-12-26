#include "signin.h"
#include <windows.h>
#include <roapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <filesystem>
#include <thread>

namespace tis::signin {
using namespace winrt::Windows::ApplicationModel;
namespace {
constexpr wchar_t taskId[]=L"TileinStart"; // As in packaging\AppxManifest.xml.

Task stateOf(const StartupTask& found) {
    switch (found.State()) {
    case StartupTaskState::Enabled: case StartupTaskState::EnabledByPolicy: return Task::On;
    case StartupTaskState::Disabled: return Task::Off;
    default: return Task::Refused;
    }
}
// Windows is waited for on a thread of its own: the interface thread cannot be.
template<class Work> Task ask(Work work) {
    auto result=Task::Off;
    std::thread([&] {
        const HRESULT apartment=RoInitialize(RO_INIT_MULTITHREADED);
        try {result=work(StartupTask::GetAsync(taskId).get());}
        catch (...) {result=Task::Off;} // No such task: nothing starts.
        if (SUCCEEDED(apartment)) RoUninitialize();
    }).join();
    return result;
}
}
Task task() {return ask(stateOf);}
Task turn(bool on) {
    return ask([on](const StartupTask& found) {
        if (!on) found.Disable();
        else if (found.State()==StartupTaskState::Disabled) found.RequestEnableAsync().get();
        return stateOf(found);
    });
}
// The task takes no option, and AppInstance::GetActivatedEventArgs gives nothing on Windows
// Server 2019. The manifest names instead a copy of the program for it, in a folder of its own.
bool started() {
    wchar_t file[MAX_PATH]{};
    const auto length=GetModuleFileNameW(nullptr,file,ARRAYSIZE(file));
    return length && length<ARRAYSIZE(file) && std::filesystem::path(file).parent_path().filename()==L"signin";
}
}
