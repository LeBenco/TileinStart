// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
// Temporary diagnostic of the icon picker: see diagnostic.h.
// Fixed buffers and no exceptions: a diagnostic must never disturb the program.
#include "diagnostic.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <appmodel.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <share.h>

namespace tis {
namespace {
SRWLOCK gate=SRWLOCK_INIT;
FILE* file=nullptr;
bool opened=false;

FILE* openIn(REFKNOWNFOLDERID folder,const wchar_t* name) noexcept {
    PWSTR root=nullptr;
    FILE* result=nullptr;
    wchar_t path[1024]{};
    if (SUCCEEDED(SHGetKnownFolderPath(folder,0,nullptr,&root)) && _snwprintf_s(path,_TRUNCATE,L"%s\\%s",root,name)>0) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        // Start over rather than grow without limit.
        const bool large=GetFileAttributesExW(path,GetFileExInfoStandard,&data) && (data.nFileSizeHigh || data.nFileSizeLow>0x100000u);
        result=_wfsopen(path,large?L"w, ccs=UTF-8":L"a, ccs=UTF-8",_SH_DENYNO);
    }
    CoTaskMemFree(root);
    return result;
}
template<size_t N> void imageOf(DWORD process,wchar_t (&image)[N]) noexcept {
    image[0]=0;
    if (HANDLE handle=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,process)) {
        DWORD length=static_cast<DWORD>(N-1);
        if (!QueryFullProcessImageNameW(handle,0,image,&length)) image[0]=0;
        CloseHandle(handle);
    }
}
template<size_t N> void versionText(const wchar_t* name,wchar_t (&text)[N]) noexcept {
    DWORD size=static_cast<DWORD>(sizeof(text)-sizeof(wchar_t));
    if (RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",name,RRF_RT_REG_SZ,nullptr,text,&size)!=ERROR_SUCCESS)
        wcscpy_s(text,L"?");
}
// The gate is held.
void write(const wchar_t* format,va_list arguments) noexcept {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    fwprintf(file,L"%02u:%02u:%02u.%03u t%-6lu ",now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentThreadId());
    vfwprintf(file,format,arguments);
    fputwc(L'\n',file);
    fflush(file);
}
void line(_In_z_ _Printf_format_string_ const wchar_t* format,...) noexcept {
    va_list arguments;
    va_start(arguments,format);
    write(format,arguments);
    va_end(arguments);
}
void header() noexcept {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    line(L"======== Tile in Start, diagnostic of the icon picker, %04u-%02u-%02u",now.wYear,now.wMonth,now.wDay);
    wchar_t build[64]{},release[64]{},package[256]{},executable[1024]{};
    versionText(L"CurrentBuildNumber",build);
    versionText(L"DisplayVersion",release);
    DWORD revision=0,size=sizeof(revision);
    RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",L"UBR",RRF_RT_REG_DWORD,nullptr,&revision,&size);
    UINT32 length=ARRAYSIZE(package);
    const LONG identity=GetCurrentPackageFullName(&length,package);
    DWORD session=0;
    ProcessIdToSessionId(GetCurrentProcessId(),&session);
    line(L"Windows build %s.%lu (%s), package \"%s\" (code %ld), process %lu, session %lu, monitors %d, system dpi %u",
        build,revision,release,package,identity,GetCurrentProcessId(),session,GetSystemMetrics(SM_CMONITORS),GetDpiForSystem());
    GetModuleFileNameW(nullptr,executable,ARRAYSIZE(executable)-1);
    line(L"executable %s",executable);
}
BOOL CALLBACK listWindow(HWND window,LPARAM) noexcept {
    DWORD process=0;
    GetWindowThreadProcessId(window,&process);
    if (!IsWindowVisible(window)) return TRUE;
    if (process==GetCurrentProcessId()) {diagWindow(L"  own",window);return TRUE;}
    wchar_t type[64]{},image[1024]{};
    GetClassNameW(window,type,ARRAYSIZE(type));
    imageOf(process,image);
    if (StrStrIW(image,L"PickerHost")) diagWindow(L"  picker host",window);
    else if (!lstrcmpW(type,L"#32770")) {
        // A dialog of another program: where it is, not what it says.
        RECT r{};
        GetWindowRect(window,&r);
        diag(L"  other dialog hwnd=%p process=%lu image=%s owner=%p rect=%ld,%ld %ldx%ld",window,process,image,
            GetWindow(window,GW_OWNER),r.left,r.top,r.right-r.left,r.bottom-r.top);
    }
    return TRUE;
}
}

void diag(const wchar_t* format,...) noexcept {
    AcquireSRWLockExclusive(&gate);
    if (!opened) {
        opened=true;
        file=openIn(FOLDERID_Documents,L"TileinStart-diagnostic.log");
        if (!file) file=openIn(FOLDERID_LocalAppData,L"TileinStart\\diagnostic.log");
        if (file) header();
    }
    if (file) {
        va_list arguments;
        va_start(arguments,format);
        write(format,arguments);
        va_end(arguments);
    }
    ReleaseSRWLockExclusive(&gate);
}
void diagWindow(const wchar_t* label,HWND window) noexcept {
    if (!window || !IsWindow(window)) {diag(L"%s hwnd=%p is not a window",label,window);return;}
    wchar_t type[128]{},title[128]{},image[1024]{};
    GetClassNameW(window,type,ARRAYSIZE(type));
    GetWindowTextW(window,title,ARRAYSIZE(title));
    DWORD process=0;
    const DWORD thread=GetWindowThreadProcessId(window,&process);
    const bool own=process==GetCurrentProcessId();
    if (!own) imageOf(process,image);
    RECT r{};
    GetWindowRect(window,&r);
    diag(L"%s hwnd=%p class=%s title=\"%s\" process=%lu%s%s thread=%lu%s visible=%d style=%08llX ex=%08llX parent=%p owner=%p root=%p dpi=%u rect=%ld,%ld %ldx%ld",
        label,window,type,title,process,own?L" (this one)":L" image=",image,thread,thread==GetCurrentThreadId()?L" (current)":L"",
        static_cast<int>(IsWindowVisible(window)),static_cast<unsigned long long>(GetWindowLongPtrW(window,GWL_STYLE)),
        static_cast<unsigned long long>(GetWindowLongPtrW(window,GWL_EXSTYLE)),GetAncestor(window,GA_PARENT),GetWindow(window,GW_OWNER),
        GetAncestor(window,GA_ROOT),GetDpiForWindow(window),r.left,r.top,r.right-r.left,r.bottom-r.top);
}
void diagSnapshot(const wchar_t* label) noexcept {
    diag(L"---- %s",label);
    EnumWindows(listWindow,0);
    diagWindow(L"  foreground",GetForegroundWindow());
    wchar_t windows[MAX_PATH]{};
    const UINT prefix=GetWindowsDirectoryW(windows,ARRAYSIZE(windows));
    HANDLE modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if (modules==INVALID_HANDLE_VALUE) {diag(L"  modules: not listed, error %lu",GetLastError());return;}
    MODULEENTRY32W entry{};
    entry.dwSize=sizeof(entry);
    int foreign=0;
    // Code from outside Windows running in this process: antivirus, cloud storage, shell extensions.
    for (BOOL more=Module32FirstW(modules,&entry);more;more=Module32NextW(modules,&entry)) {
        if (entry.hModule==GetModuleHandleW(nullptr)) continue;
        if (prefix && StrCmpNIW(entry.szExePath,windows,static_cast<int>(prefix))==0) continue;
        diag(L"  module from outside Windows: %s",entry.szExePath);
        ++foreign;
    }
    CloseHandle(modules);
    diag(L"  modules from outside Windows: %d",foreign);
}
void diagStack(const wchar_t* label) noexcept {
    void* frames[40]{};
    const USHORT count=CaptureStackBackTrace(1,ARRAYSIZE(frames),frames,nullptr);
    wchar_t text[2048]{};
    size_t used=0;
    for (USHORT i=0;i<count && used+80<ARRAYSIZE(text);++i) {
        HMODULE module=nullptr;
        wchar_t path[MAX_PATH]{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(frames[i]),&module) && module)
            GetModuleFileNameW(module,path,ARRAYSIZE(path)-1);
        const int added=_snwprintf_s(text+used,ARRAYSIZE(text)-used,_TRUNCATE,L"%s%.48s+0x%llX",i?L" < ":L"",path[0]?PathFindFileNameW(path):L"?",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i])-reinterpret_cast<uintptr_t>(module)));
        if (added<0) break;
        used+=static_cast<size_t>(added);
    }
    diag(L"%s: %s",label,text);
}
}
