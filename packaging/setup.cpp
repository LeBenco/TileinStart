// Setup of Tile in Start.
//
// The package of Tile in Start is signed with its author's own certificate, which Windows does
// not know: Windows installs the package only on a machine that trusts that certificate. This
// program carries the package and the certificate. It says so and asks, has an elevated copy of
// itself add the certificate to the Trusted People of the machine, installs the package for the
// current user, then starts Tile in Start.
//
//   setup.exe            asks when the certificate is not trusted yet, installs, starts
//   setup.exe --quiet    no question and no message: installs when the certificate is trusted
//   setup.exe --trust    only adds the certificate; needs administrator rights
//
// Exit code: 0 installed (or certificate added), 1 failed, 2 declined, 3 certificate not trusted.
#include <windows.h>
#include <wincrypt.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <cstdint>
#include <cwchar>
#include <string>
#include <vector>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Management.Deployment.h>

namespace {
using std::wstring;

// As numbered in setup.rc.
constexpr int PackageResource=1,CertificateResource=2;
// As named in AppxManifest.xml.
constexpr wchar_t PackageName[]=L"Benco.TileinStart",ApplicationId[]=L"TileinStart";
#define WIDE_(value) L#value
#define WIDE(value) WIDE_(value)
constexpr wchar_t Version[]=WIDE(PACKAGE_VERSION);
enum Exit : std::uint8_t {Done=0,Failed=1,Declined=2,NotTrusted=3};

struct Texts {
    const wchar_t *title,*unknown,*needed,*broken,*notAdded,*notInstalled,*code,*startIt;
};
constexpr Texts English{
    L"Tile in Start %s Setup",
    L"Tile in Start is signed with its author's own certificate, which Windows does not know:",
    L"To install Tile in Start, this certificate must be added to the Trusted People of this computer. Windows will then accept "
    L"any package signed with it. This step needs administrator rights.\n\nAdd the certificate and install Tile in Start?",
    L"This setup program is damaged.",
    L"The certificate was not added. Tile in Start is not installed.",
    L"Windows could not install Tile in Start.",
    L"Code",
    L"Tile in Start is installed. Open it from the Start menu.",
};
// The same texts in French, for a Windows displayed in French.
constexpr Texts French{
    L"Installation de Tile in Start %s",
    L"Tile in Start est signé par le certificat de son auteur, que Windows ne connaît pas :",
    L"Pour installer Tile in Start, ce certificat doit être ajouté aux Personnes autorisées de cet ordinateur. Windows acceptera "
    L"ensuite tout paquet signé par lui. Cette étape demande les droits d’administrateur.\n\nAjouter le certificat et installer Tile in Start ?",
    L"Ce programme d’installation est endommagé.",
    L"Le certificat n’a pas été ajouté. Tile in Start n’est pas installé.",
    L"Windows n’a pas pu installer Tile in Start.",
    L"Code",
    L"Tile in Start est installé. Ouvrez-le depuis le menu Démarrer.",
};

// What this program carries: the package, or its certificate.
std::vector<BYTE> carried(int id) {
    const HRSRC found=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    const HGLOBAL loaded=found?LoadResource(nullptr,found):nullptr;
    const auto* bytes=loaded?static_cast<const BYTE*>(LockResource(loaded)):nullptr;
    if (!bytes) return {};
    return {bytes,bytes+SizeofResource(nullptr,found)};
}
struct Certificate {
    PCCERT_CONTEXT context=nullptr;
    explicit Certificate(const std::vector<BYTE>& bytes) {
        if (!bytes.empty()) context=CertCreateCertificateContext(X509_ASN_ENCODING|PKCS_7_ASN_ENCODING,bytes.data(),static_cast<DWORD>(bytes.size()));
    }
    Certificate(const Certificate&)=delete;
    Certificate& operator=(const Certificate&)=delete;
    ~Certificate() {if (context) CertFreeCertificateContext(context);}
    wstring subject() const {
        wchar_t name[256]{};
        CertGetNameStringW(context,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,name,ARRAYSIZE(name));
        return name;
    }
    wstring thumbprint() const {
        BYTE hash[20]{};
        DWORD size=sizeof(hash);
        if (!CertGetCertificateContextProperty(context,CERT_SHA1_HASH_PROP_ID,hash,&size)) return {};
        wstring text;
        for (DWORD i=0;i<size;++i) {
            wchar_t pair[3]{};
            swprintf_s(pair,L"%02X",hash[i]);
            text+=pair;
        }
        return text;
    }
};
// The Trusted People of the machine: the certificates whose packages Windows installs.
struct TrustedPeople {
    HCERTSTORE store;
    explicit TrustedPeople(bool write):
        store(CertOpenStore(CERT_STORE_PROV_SYSTEM_W,0,0,CERT_SYSTEM_STORE_LOCAL_MACHINE|CERT_STORE_OPEN_EXISTING_FLAG|(write?0u:CERT_STORE_READONLY_FLAG),L"TrustedPeople")) {}
    TrustedPeople(const TrustedPeople&)=delete;
    TrustedPeople& operator=(const TrustedPeople&)=delete;
    ~TrustedPeople() {if (store) CertCloseStore(store,0);}
    bool holds(const Certificate& certificate) const {
        const PCCERT_CONTEXT found=store?CertFindCertificateInStore(store,X509_ASN_ENCODING|PKCS_7_ASN_ENCODING,0,CERT_FIND_EXISTING,certificate.context,nullptr):nullptr;
        if (found) CertFreeCertificateContext(found);
        return found!=nullptr;
    }
    bool add(const Certificate& certificate) const {
        return store && CertAddCertificateContextToStore(store,certificate.context,CERT_STORE_ADD_REPLACE_EXISTING,nullptr);
    }
};
// An elevated copy of this program adds the certificate: Windows asks the user first.
bool elevate() {
    wchar_t self[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,self,ARRAYSIZE(self));
    if (!length || length>=ARRAYSIZE(self)) return false;
    SHELLEXECUTEINFOW run{};
    run.cbSize=sizeof(run);
    run.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    run.lpVerb=L"runas";
    run.lpFile=self;
    run.lpParameters=L"--trust";
    run.nShow=SW_HIDE;
    if (!ShellExecuteExW(&run) || !run.hProcess) return false;
    WaitForSingleObject(run.hProcess,INFINITE);
    DWORD code=Failed;
    GetExitCodeProcess(run.hProcess,&code);
    CloseHandle(run.hProcess);
    return code==Done;
}
// The package as a file, which is how Windows takes it. Empty when it could not be written.
wstring unpack(const std::vector<BYTE>& package) {
    wchar_t folder[MAX_PATH+1]{};
    const DWORD length=GetTempPathW(ARRAYSIZE(folder),folder);
    if (package.empty() || !length || length>=ARRAYSIZE(folder)) return {};
    wstring file=wstring(folder)+L"TileinStart-setup-"+std::to_wstring(GetCurrentProcessId())+L".msix";
    const HANDLE out=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (out==INVALID_HANDLE_VALUE) return {};
    DWORD written=0;
    const bool whole=WriteFile(out,package.data(),static_cast<DWORD>(package.size()),&written,nullptr) && written==package.size();
    CloseHandle(out);
    if (whole) return file;
    DeleteFileW(file.c_str());
    return {};
}
struct Outcome {
    HRESULT code=S_OK;
    wstring text;
};
// Installs the package for the current user, or updates it, closing Tile in Start if it runs.
Outcome install(const wstring& file) {
    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Management::Deployment;
    try {
        const PackageManager manager;
        const auto operation=manager.AddPackageAsync(Uri{file},nullptr,DeploymentOptions::ForceApplicationShutdown);
        const HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!done) return {HRESULT_FROM_WIN32(GetLastError()),{}};
        operation.Completed([done](const auto&,AsyncStatus) {SetEvent(done);});
        WaitForSingleObject(done,INFINITE);
        CloseHandle(done);
        if (operation.Status()==AsyncStatus::Completed) return {};
        Outcome failed{operation.ErrorCode().value,{}};
        if (SUCCEEDED(failed.code)) failed.code=E_FAIL;
        failed.text=operation.GetResults().ErrorText().c_str();
        return failed;
    } catch (const winrt::hresult_error& error) {
        return {error.code().value,wstring(error.message())};
    }
}
// Starts the installed application: at its first run it opens its settings.
bool start() {
    using namespace winrt::Windows::Management::Deployment;
    try {
        wstring family;
        for (const auto& package:PackageManager().FindPackagesForUser(L"")) {
            // Windows keeps the name as it was written when the package was first installed.
            const auto name=package.Id().Name();
            if (CompareStringOrdinal(name.c_str(),-1,PackageName,-1,TRUE)==CSTR_EQUAL) family=package.Id().FamilyName().c_str();
        }
        if (family.empty()) return false;
        winrt::com_ptr<IApplicationActivationManager> activation;
        if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(activation.put())))) return false;
        DWORD process=0;
        return SUCCEEDED(activation->ActivateApplication((family+L"!"+ApplicationId).c_str(),nullptr,AO_NONE,&process));
    } catch (const winrt::hresult_error&) {
        return false;
    }
}
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR arguments,int) {
    const wstring line=arguments?arguments:L"";
    const bool quiet=line.find(L"--quiet")!=wstring::npos;
    const Texts& text=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_FRENCH?French:English;
    wchar_t title[96]{};
    swprintf_s(title,text.title,Version);
    const auto say=[&](const wstring& message,UINT icon) {
        if (!quiet) MessageBoxW(nullptr,message.c_str(),title,icon|MB_SETFOREGROUND);
    };
    const Certificate certificate(carried(CertificateResource));
    if (!certificate.context) {
        say(text.broken,MB_ICONERROR);
        return Failed;
    }
    if (line.find(L"--trust")!=wstring::npos) return TrustedPeople(true).add(certificate)?Done:Failed;
    if (!TrustedPeople(false).holds(certificate)) {
        if (quiet) return NotTrusted;
        const wstring question=wstring(text.unknown)+L"\n\n"+certificate.subject()+L"\nSHA-1 "+certificate.thumbprint()+L"\n\n"+text.needed;
        if (MessageBoxW(nullptr,question.c_str(),title,MB_ICONWARNING|MB_OKCANCEL|MB_DEFBUTTON2|MB_SETFOREGROUND)!=IDOK) return Declined;
        if (!elevate() || !TrustedPeople(false).holds(certificate)) {
            say(text.notAdded,MB_ICONERROR);
            return Failed;
        }
    }
    winrt::init_apartment();
    const wstring file=unpack(carried(PackageResource));
    if (file.empty()) {
        say(text.broken,MB_ICONERROR);
        return Failed;
    }
    const Outcome outcome=install(file);
    DeleteFileW(file.c_str());
    if (FAILED(outcome.code)) {
        wchar_t code[16]{};
        swprintf_s(code,L"0x%08X",static_cast<unsigned>(outcome.code));
        say(wstring(text.notInstalled)+L"\n\n"+outcome.text+(outcome.text.empty()?L"":L"\n")+text.code+L" "+code,MB_ICONERROR);
        return Failed;
    }
    if (!quiet && !start()) say(text.startIt,MB_ICONINFORMATION);
    return Done;
}
