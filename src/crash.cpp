#include "crash.h"
#include <windows.h>
#include <winrt/base.h>
#include <wil/result.h>
#include <appmodel.h> // After WIL, which otherwise expects a newer SDK for it.
#include <algorithm>
#include <atomic>
#include <csignal>
#include <exception>
#include <vector>

namespace tis {
namespace {
namespace fs = std::filesystem;
constexpr unsigned Notes=48,NoteLength=200,Kept=10;
wchar_t notes[Notes][NoteLength];
std::atomic<unsigned> noted{0};
wchar_t folder[600];   // With its final backslash.
wchar_t identity[300]; // Package and version, or "unpackaged".
wchar_t windows[64];
DWORD stamp=0;         // Link time of the program, as the .map file and Windows give it.
ULONGLONG started=0;
std::atomic<bool> reporting{false};
HANDLE report=INVALID_HANDLE_VALUE; // Left open while the C++ runtime turns an exception into abort().
LPTOP_LEVEL_EXCEPTION_FILTER previous=nullptr;

// Everything below runs in a failing program: fixed buffers, system calls only.
void line(HANDLE file,const wchar_t* format,...) noexcept {
    wchar_t text[1024+3]; // wvsprintfW never writes more than 1024 characters.
    va_list arguments;
    va_start(arguments,format);
    int length=wvsprintfW(text,format,arguments);
    va_end(arguments);
    if (length<0) length=0;
    text[length]=L'\r'; text[length+1]=L'\n'; text[length+2]=0;
    char utf8[3*(1024+3)];
    const int bytes=WideCharToMultiByte(CP_UTF8,0,text,length+2,utf8,sizeof(utf8),nullptr,nullptr);
    DWORD written=0;
    if (bytes>0) WriteFile(file,utf8,static_cast<DWORD>(bytes),&written,nullptr);
}
HANDLE open(const wchar_t* reason) noexcept {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t path[1024+1];
    wsprintfW(path,L"%scrash-%04u%02u%02u-%02u%02u%02u.log",folder,now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
    const HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) return file;
    line(file,L"Tile in Start - %s - build %08X",identity,stamp);
    line(file,L"%s - %04u-%02u-%02u %02u:%02u:%02u - after %u s - thread %u",windows,now.wYear,now.wMonth,now.wDay,
         now.wHour,now.wMinute,now.wSecond,static_cast<unsigned>((GetTickCount64()-started)/1000),GetCurrentThreadId());
    line(file,L"%s",reason);
    return file;
}
void frames(HANDLE file,void* const* address,unsigned count) noexcept {
    line(file,L"Call stack:");
    for (unsigned i=0;i<count;++i) {
        HMODULE module=nullptr;
        wchar_t path[MAX_PATH];
        const DWORD length=GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                              static_cast<LPCWSTR>(address[i]),&module) && module?GetModuleFileNameW(module,path,MAX_PATH):0;
        if (!length) { line(file,L"  %p",address[i]); continue; }
        const wchar_t* name=path;
        for (DWORD at=0;at<length;++at) if (path[at]==L'\\') name=path+at+1;
        line(file,L"  %s+0x%X",name,static_cast<unsigned>(reinterpret_cast<ULONG_PTR>(address[i])-reinterpret_cast<ULONG_PTR>(module)));
    }
}
void activity(HANDLE file) noexcept {
    const unsigned total=noted.load();
    line(file,L"Last activity (seconds since start):");
    for (unsigned i=total>Notes?total-Notes:0;i<total;++i) line(file,L"  %s",notes[i%Notes]);
}
// The stack of the faulting code, from the processor state Windows recorded.
unsigned walk(const CONTEXT& from,void** address,unsigned capacity) {
    CONTEXT context=from;
    unsigned count=0;
    __try {
        while (count<capacity && context.Rip) {
            address[count++]=reinterpret_cast<void*>(context.Rip);
            DWORD64 base=0;
            if (const auto function=RtlLookupFunctionEntry(context.Rip,&base,nullptr)) {
                void* handler=nullptr;
                DWORD64 frame=0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER,base,context.Rip,function,&context,&handler,&frame,nullptr);
            } else { // A leaf function: the return address is on top of the stack.
                context.Rip=*reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp+=8;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return count;
}
// What a C++ exception says, when abort() follows one that nothing caught.
void describe(HANDLE file) noexcept {
    try {
        const auto current=std::current_exception();
        if (!current) return;
        std::rethrow_exception(current);
    } catch (const winrt::hresult_error& error) {
        line(file,L"C++/WinRT exception 0x%08X: %s",static_cast<unsigned>(error.code().value),error.message().c_str());
    } catch (const wil::ResultException& error) {
        const auto& failure=error.GetFailureInfo();
        line(file,L"WIL exception 0x%08X at %hs:%u",static_cast<unsigned>(failure.hr),failure.pszFile?failure.pszFile:"?",failure.uLineNumber);
    } catch (const std::exception& error) {
        line(file,L"C++ exception: %hs",error.what());
    } catch (...) {
        line(file,L"C++ exception of another type");
    }
}
constexpr DWORD CppException=0xE06D7363;
LONG WINAPI unhandled(EXCEPTION_POINTERS* pointers) {
    const auto& record=*pointers->ExceptionRecord;
    if (!reporting.exchange(true)) {
        wchar_t reason[160];
        if (record.ExceptionCode==CppException) lstrcpyW(reason,L"Unhandled C++ exception");
        else if (record.ExceptionCode==EXCEPTION_ACCESS_VIOLATION && record.NumberParameters>=2)
            wsprintfW(reason,L"Access violation %s address %p",record.ExceptionInformation[0]==1?L"writing":
                      record.ExceptionInformation[0]==8?L"executing":L"reading",reinterpret_cast<void*>(record.ExceptionInformation[1]));
        else wsprintfW(reason,L"Exception 0x%08X",record.ExceptionCode);
        const HANDLE file=open(reason);
        if (file!=INVALID_HANDLE_VALUE) {
            void* stack[62];
            frames(file,stack,walk(*pointers->ContextRecord,stack,ARRAYSIZE(stack)));
            activity(file);
            // For a C++ exception the runtime calls abort() next. Its handler adds the message.
            if (record.ExceptionCode==CppException) report=file;
            else CloseHandle(file);
        }
    }
    return previous?previous(pointers):EXCEPTION_CONTINUE_SEARCH;
}
void aborted(int) {
    HANDLE file=report;
    if (file==INVALID_HANDLE_VALUE && !reporting.exchange(true)) {
        // Without a prior exception report: a noexcept function let an exception out, a
        // thread object was destroyed while running, or the runtime gave up.
        file=open(L"abort()");
        if (file!=INVALID_HANDLE_VALUE) {
            void* stack[62];
            frames(file,stack,CaptureStackBackTrace(0,ARRAYSIZE(stack),stack,nullptr));
            activity(file);
        }
    }
    if (file==INVALID_HANDLE_VALUE) return;
    describe(file);
    report=INVALID_HANDLE_VALUE;
    CloseHandle(file);
}
// WIL stops the program at once on some failures, past every handler above.
void __stdcall wilFailure(const wil::FailureInfo& failure) noexcept {
    if (failure.type!=wil::FailureType::FailFast || reporting.exchange(true)) return;
    wchar_t reason[400];
    wsprintfW(reason,L"WIL fail-fast 0x%08X at %hs:%u",static_cast<unsigned>(failure.hr),failure.pszFile?failure.pszFile:"?",failure.uLineNumber);
    const HANDLE file=open(reason);
    if (file==INVALID_HANDLE_VALUE) return;
    void* stack[62];
    frames(file,stack,CaptureStackBackTrace(0,ARRAYSIZE(stack),stack,nullptr));
    activity(file);
    CloseHandle(file);
}
}
void note(const std::wstring& text) noexcept {
    wchar_t* const target=notes[noted.fetch_add(1)%Notes];
    const ULONGLONG elapsed=GetTickCount64()-started;
    const int prefix=wsprintfW(target,L"%u.%03u ",static_cast<unsigned>(elapsed/1000),static_cast<unsigned>(elapsed%1000));
    lstrcpynW(target+prefix,text.c_str(),static_cast<int>(NoteLength)-prefix);
}
void installCrashLog(const fs::path& directory) {
    const auto path=directory.native()+L"\\";
    if (path.size()>=ARRAYSIZE(folder)) return;
    lstrcpyW(folder,path.c_str());
    started=GetTickCount64();
    UINT32 length=ARRAYSIZE(identity);
    if (GetCurrentPackageFullName(&length,identity)!=ERROR_SUCCESS) lstrcpyW(identity,L"unpackaged");
    RTL_OSVERSIONINFOW version{sizeof(version)};
    using Query=LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    if (const auto ntdll=GetModuleHandleW(L"ntdll.dll"))
        if (const auto query=reinterpret_cast<Query>(GetProcAddress(ntdll,"RtlGetVersion"))) query(&version);
    wsprintfW(windows,L"Windows %u.%u.%u",version.dwMajorVersion,version.dwMinorVersion,version.dwBuildNumber);
    const auto image=reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    stamp=reinterpret_cast<const IMAGE_NT_HEADERS*>(image+reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew)->FileHeader.TimeDateStamp;

    // Earlier reports stay for the user to send. Only the oldest ones go.
    std::error_code ec;
    std::vector<fs::path> reports;
    for (fs::directory_iterator at(directory,ec),end;!ec && at!=end;at.increment(ec)) {
        const auto name=at->path().filename().native();
        if (name.rfind(L"crash-",0)==0 && at->path().extension()==L".log") reports.push_back(at->path());
    }
    std::sort(reports.begin(),reports.end());
    for (size_t i=0;i+Kept<=reports.size();++i) fs::remove(reports[i],ec);

    previous=SetUnhandledExceptionFilter(unhandled);
    signal(SIGABRT,aborted); // One handler for the whole process, unlike set_terminate.
    wil::SetResultLoggingCallback(wilFailure);
}
}
