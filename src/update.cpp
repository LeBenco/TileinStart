#include "update.h"
#include "download.h"
#include <bcrypt.h>
#include <roapi.h>
#include <wil/resource.h>
#include <appmodel.h> // After WIL, which wraps functions that the older SDKs lack once it is there.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>
#include <fstream>
#include <mutex>
#include <thread>

namespace tis::update {
namespace {
constexpr wchar_t releaseFile[]=L"https://github.com/LeBenco/TileinStart/releases/latest/download/TileinStart-update.txt";
constexpr size_t largestFile=1024;

std::mutex gate;
State shared;       // Under the gate.
std::thread worker; // The rest belongs to the interface thread.
wil::unique_event_nothrow stopping;
HWND watcher=nullptr;
UINT notice=0;

template<class Edit> void change(Edit edit) {
    {
        const std::lock_guard lock(gate);
        edit(shared);
    }
    PostMessageW(watcher,notice,0,0);
}

std::string sha256(const std::string& bytes) {
    std::array<UCHAR,32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                   static_cast<ULONG>(bytes.size()),digest.data(),static_cast<ULONG>(digest.size()))!=0) return {};
    std::string result;
    for (const unsigned byte:digest) for (const unsigned half:{byte>>4u,byte&15u}) result+="0123456789abcdef"[half];
    return result;
}
DWORD download(const Release& release,std::string& package) {
    int shown=0;
    const DWORD error=download::fetch(stopping.get(),packageAddress(release.version),release.size,package,[&](std::uint64_t received) {
        const int percent=static_cast<int>(received*100/release.size);
        if (percent!=std::exchange(shown,percent)) change([&](State& s) {s.percent=percent;});
    });
    if (error) return error;
    return package.size()==release.size && sha256(package)==release.sha256?ERROR_SUCCESS:ERROR_INVALID_DATA;
}
// Windows starts again only a program that has run for a minute when it is closed. This is also
// the last moment to give up.
void awaitMinute() {
    FILETIME started{},ended{},kernel{},user{},time{};
    GetProcessTimes(GetCurrentProcess(),&started,&ended,&kernel,&user);
    GetSystemTimeAsFileTime(&time);
    const auto age=(ULARGE_INTEGER{{time.dwLowDateTime,time.dwHighDateTime}}.QuadPart-ULARGE_INTEGER{{started.dwLowDateTime,started.dwHighDateTime}}.QuadPart)/10000;
    if (stopping.wait(age<61000?static_cast<DWORD>(61000-age):0)) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_CANCELLED));
}
// Returns only when Windows refuses the package: it closes this program to install it. Windows
// takes the package for an update only when its publisher signed it and its version is higher.
void deploy(const std::string& package,const Version& version,const wstring& restart) {
    // A folder of the package itself: a file written elsewhere in AppData would be hidden from Windows.
    const fs::path folder(winrt::Windows::Storage::ApplicationData::Current().TemporaryFolder().Path().c_str());
    std::error_code ignored;
    for (const auto& old:fs::directory_iterator(folder,ignored)) if (old.path().extension()==L".msix") fs::remove(old.path(),ignored);
    const auto file=folder/(L"TileinStart-"+text(version)+L".msix");
    {
        std::ofstream out(file,std::ios::binary);
        out.write(package.data(),static_cast<std::streamsize>(package.size()));
        if (!out.flush()) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
    }
    awaitMinute();
    winrt::check_hresult(RegisterApplicationRestart(restart.c_str(),RESTART_NO_CRASH|RESTART_NO_HANG|RESTART_NO_REBOOT));
    const auto forget=wil::scope_exit([&] {
        UnregisterApplicationRestart();
        fs::remove(file,ignored);
    });
    using namespace winrt::Windows::Management::Deployment;
    PackageManager().AddPackageAsync(winrt::Windows::Foundation::Uri(file.wstring()),nullptr,DeploymentOptions::ForceApplicationShutdown).get();
}
bool busy() {
    const auto step=state().step;
    return step==Step::Checking || step==Step::Downloading || step==Step::Installing;
}
template<class Work> void start(Step step,Work work) {
    if (!watcher || busy()) return;
    if (worker.joinable()) worker.join(); // It has nothing left to do.
    if (!stopping && FAILED(stopping.create(wil::EventOptions::ManualReset))) return;
    stopping.ResetEvent();
    change([step](State& s) {s.step=step;s.percent=0;s.error=S_OK;});
    worker=std::thread([work=std::move(work)] {
        // Whatever stops the work, above all a lack of memory, the program goes on.
        try {work();}
        catch (...) {change([](State& s) {s.step=Step::Idle;s.error=E_FAIL;});}
    });
}
void look(bool automatic) {
    start(Step::Checking,[automatic] {
        std::string file;
        DWORD error=download::fetch(stopping.get(),releaseFile,largestFile,file);
        const auto latest=parse(file);
        if (!error && !latest) error=ERROR_INVALID_DATA;
        change([&](State& s) {
            s.automatic=automatic;
            s.step=Step::Idle;
            if (error) {
                if (error!=ERROR_CANCELLED) s.error=HRESULT_FROM_WIN32(error);
                return;
            }
            s.release=*latest;
            s.step=latest->version>current()?Step::Available:Step::UpToDate;
        });
    });
}
// A text of the version resource of this program.
wstring versionText(const wchar_t* name) {
    wchar_t file[MAX_PATH]{};
    GetModuleFileNameW(nullptr,file,ARRAYSIZE(file)-1);
    DWORD unused=0;
    std::vector<BYTE> block(GetFileVersionInfoSizeW(file,&unused));
    void* value=nullptr;
    UINT length=0;
    if (block.empty() || !GetFileVersionInfoW(file,0,static_cast<DWORD>(block.size()),block.data()) ||
        !VerQueryValueW(block.data(),(wstring(L"\\StringFileInfo\\040904B0\\")+name).c_str(),&value,&length) || !length) return {};
    return static_cast<const wchar_t*>(value);
}
// "1.2.3", each number short and without a leading zero.
std::optional<Version> readVersion(const std::string& line) {
    Version version{};
    size_t at=0;
    for (size_t part=0;part<version.size();++part) {
        if (part) {
            if (at>=line.size() || line[at]!='.') return {};
            ++at;
        }
        const size_t first=at;
        while (at<line.size() && line[at]>='0' && line[at]<='9') version[part]=version[part]*10+(line[at++]-'0');
        if (at==first || at-first>4 || (at-first>1 && line[first]=='0')) return {};
    }
    if (at!=line.size()) return {};
    return version;
}
constexpr wchar_t checkKey[]=L"Software\\TileinStart\\Updates",checkName[]=L"LastCheck";
}

std::optional<Release> parse(const std::string& file) {
    std::array<std::string,4> lines;
    size_t at=0;
    if (file.size()>largestFile) return {};
    for (auto& line:lines) {
        const auto end=file.find('\n',at);
        if (end==std::string::npos) return {};
        line=file.substr(at,end-at);
        at=end+1;
    }
    if (at!=file.size() || lines[0]!="TSUP") return {};
    const auto version=readVersion(lines[1]);
    if (!version) return {};
    Release release{*version,lines[2]};
    if (release.sha256.size()!=64 || release.sha256.find_first_not_of("0123456789abcdef")!=std::string::npos) return {};
    if (lines[3].empty() || lines[3].size()>10 || lines[3].front()=='0' || lines[3].find_first_not_of("0123456789")!=std::string::npos) return {};
    release.size=std::stoull(lines[3]);
    if (release.size>largestPackage) return {};
    return release;
}
wstring text(const Version& version) {
    return std::to_wstring(version[0])+L"."+std::to_wstring(version[1])+L"."+std::to_wstring(version[2]);
}
wstring packageAddress(const Version& version) {
    return wstring(repository)+L"/releases/download/v"+text(version)+L"/TileinStart_"+text(version)+L".0_x64.msix";
}
wstring releaseAddress(const Version& version) {return wstring(repository)+L"/releases/tag/v"+text(version);}
Version current() {
    static const Version version=[] {
        std::string plain;
        for (const wchar_t c:versionText(L"ProductVersion")) plain+=static_cast<char>(c);
        return readVersion(plain).value_or(Version{});
    }();
    return version;
}
wstring copyright() {return versionText(L"LegalCopyright");}
bool packaged() {
    UINT32 length=0;
    return GetCurrentPackageFullName(&length,nullptr)!=APPMODEL_ERROR_NO_PACKAGE;
}
State state() {
    const std::lock_guard lock(gate);
    return shared;
}
wstring describe(HRESULT error) {
    const DWORD code=HRESULT_FACILITY(error)==FACILITY_WIN32?HRESULT_CODE(error):static_cast<DWORD>(error);
    wil::unique_hlocal_string message;
    // The errors of the network have their texts in the library that reports them.
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_FROM_HMODULE|FORMAT_MESSAGE_IGNORE_INSERTS,
                   GetModuleHandleW(L"wininet.dll"),code,0,reinterpret_cast<PWSTR>(message.put()),0,nullptr);
    wstring result=message?message.get():L"";
    while (!result.empty() && (iswspace(result.back()) || result.back()==L'.')) result.pop_back();
    if (!result.empty()) return result;
    wchar_t number[16]{};
    swprintf_s(number,L"0x%08lX",static_cast<unsigned long>(error));
    return number;
}
void watch(HWND window,UINT message) {
    watcher=window;
    notice=message;
}
void check() {look(false);}
bool due(std::uint64_t last,std::uint64_t now) {
    constexpr std::uint64_t week=7ull*24*60*60*10000000;
    // A date still to come was written by a clock that has been set back since.
    return last>now || now-last>=week;
}
void checkWhenDue() {
    if (!watcher || busy()) return;
    static std::uint64_t last=[] {
        std::uint64_t value=0;
        DWORD size=sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER,checkKey,checkName,RRF_RT_REG_QWORD,nullptr,&value,&size);
        return value;
    }();
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    const std::uint64_t moment=ULARGE_INTEGER{{time.dwLowDateTime,time.dwHighDateTime}}.QuadPart;
    if (!due(last,moment)) return;
    last=moment;
    RegSetKeyValueW(HKEY_CURRENT_USER,checkKey,checkName,REG_QWORD,&last,sizeof(last));
    look(true);
}
void install(const wstring& restart) {
    const auto found=state();
    if (found.step!=Step::Available) return;
    start(Step::Downloading,[release=found.release,restart] {
        HRESULT result=S_OK;
        const HRESULT apartment=RoInitialize(RO_INIT_MULTITHREADED);
        try {
            std::string package;
            if (const DWORD error=download(release,package)) result=HRESULT_FROM_WIN32(error);
            else {
                change([](State& s) {s.step=Step::Installing;});
                deploy(package,release.version,restart);
            }
        } catch (...) {
            result=winrt::to_hresult();
        }
        if (SUCCEEDED(apartment)) RoUninitialize();
        // The release is still there to be tried again.
        change([result](State& s) {
            s.step=Step::Available;
            s.automatic=false;
            s.error=result==HRESULT_FROM_WIN32(ERROR_CANCELLED)?S_OK:result;
        });
    });
}
void cancel() {
    if (stopping) stopping.SetEvent();
}
void stop() {
    cancel();
    if (!worker.joinable()) return;
    // Windows is waiting for this program to end: the installation cannot be waited for.
    if (state().step==Step::Installing) worker.detach();
    else worker.join();
}
}
