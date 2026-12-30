#pragma once
#include "platform.h"
#include <functional>
#include <wil/resource.h>

namespace tis {
// Waits for an operation of Windows. "follow" gives it what to call when it ends, which may come
// late. False when the event comes first, or when Windows has not answered after ten seconds.
inline bool ended(HANDLE stopping,const std::function<void(std::function<void()>)>& follow) {
    const auto done=std::make_shared<wil::unique_event_nothrow>();
    if (FAILED(done->create(wil::EventOptions::ManualReset))) return false;
    follow([done] {done->SetEvent();});
    const HANDLE events[]={done->get(),stopping};
    return WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,10000)==WAIT_OBJECT_0;
}
}
