#pragma once
#include "platform.h"
#include <cstdint>
#include <functional>
#include <string>

namespace tis::download {
// Reads the whole answer of an HTTPS address, which may not be longer than the limit. The event
// gives it up at once. "progress" is told how many bytes have come. Gives a Windows error.
DWORD fetch(HANDLE cancelled,const wstring& address,std::uint64_t limit,std::string& answer,
            const std::function<void(std::uint64_t)>& progress={});
}
