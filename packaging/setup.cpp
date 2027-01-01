// Setup of Tile in Start.
//
// The package of Tile in Start is signed with its author's own certificate, which Windows does
// not know: Windows installs the package only on a machine that trusts that certificate. This
// program carries the package and the certificate. Its window asks when to use Tile in Start, or
// says which version it replaces. When the certificate is not trusted yet, it says so and has an
// elevated copy of itself add it to the Trusted People of the machine. It then installs the
// package for the current user and starts Tile in Start.
//
//   setup.exe            the window
//   setup.exe --quiet    no window: installs when the certificate is trusted, starts nothing
//   setup.exe --trust    only adds the certificate; needs administrator rights
//
// Exit code: 0 installed (or certificate added), 1 failed, 2 declined, 3 certificate not trusted.
#include <windows.h>
#include <commctrl.h>
#include <wincrypt.h>
#include <shellapi.h>
#include <shobjidl.h>
#include "setup.h"
#include <array>
#include <cstdint>
#include <cwchar>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Management.Deployment.h>
#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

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

// %1 is the version installed, %2 the one that this program carries.
struct Texts {
    const wchar_t *title,*caption;
    const wchar_t *install,*update,*again,*next,*back,*cancel,*finish,*close;
    const wchar_t *installTitle,*when,*once,*always;
    const wchar_t *updateTitle,*replaces,*againTitle,*already,*kept,*newerTitle,*newer;
    const wchar_t *newsTitle,*news;
    const wchar_t *trustTitle,*unknown,*needed,*notAdded;
    const wchar_t *workTitle,*wait,*preparing,*installing,*starting;
    const wchar_t *doneTitle,*active,*inactive,*failedTitle,*notInstalled,*broken,*code;
};
constexpr Texts English{
    L"Tile in Start Setup",L"Start menu\r\nwith tiles",
    L"&Install",L"&Update",L"&Reinstall",L"&Next >",L"< &Back",L"Cancel",L"&Finish",L"&Close",
    L"Install Tile in Start",L"When should Tile in Start be active for your account?",L"For this &session only",L"Now and every time I sign &in",
    L"Update Tile in Start",L"Version %1 will be replaced by version %2.",L"Reinstall Tile in Start",L"Version %2 is already installed.",
    L"Your tiles and your settings are kept.\r\n\r\nTile in Start closes during the installation.",
    L"A newer version is installed",L"Version %1 is installed. This program installs version %2: it changed nothing.",
    L"What's new",
    L"\u2022 Show the menu in full screen or in a window that you can resize.\r\n\r\n"
    L"\u2022 Follow your notifications, the music being played and the widgets of Windows 11 on your tiles.\r\n\r\n"
    L"\u2022 Leave a group without a title.",
    L"Certificate of Tile in Start",L"Windows does not know the author of Tile in Start.",
    L"To install Tile in Start, the certificate of its author must be added to the Trusted People of this computer. Windows will then accept "
    L"any package signed with it.\r\n\r\nThis step needs administrator rights.",
    L"The certificate was not added. Tile in Start is not installed.",
    L"Installing",L"Please wait while Tile in Start is being installed.",L"Preparing the package\u2026",L"Installing version %2\u2026",L"Starting in the background\u2026",
    L"Tile in Start is installed",
    L"Version %2 is running in the background.\r\n\r\nClick Start or press the Windows key to show your tiles.\r\n\r\n"
    L"To change the settings, open the Tile in Start shortcut.",
    L"Version %2 is installed.\r\n\r\nTo turn it on, open Tile in Start from the Start menu.",
    L"Installation stopped",L"Windows could not install Tile in Start.",L"This setup program is damaged.",L"Code",
};
// The same texts in French, for a Windows displayed in French.
constexpr Texts French{
    L"Installation de Tile in Start",L"Menu Démarrer\r\nen tuiles",
    L"&Installer",L"&Mettre à jour",L"&Réinstaller",L"&Suivant >",L"< &Précédent",L"Annuler",L"&Terminer",L"&Fermer",
    L"Installer Tile in Start",L"Quand souhaitez-vous activer Tile in Start pour votre compte ?",L"Pour cette &session uniquement",L"Maintenant et à chaque &ouverture de session",
    L"Mettre à jour Tile in Start",L"La version %1 sera remplacée par la version %2.",L"Réinstaller Tile in Start",L"La version %2 est déjà installée.",
    L"Vos tuiles et vos réglages sont conservés.\r\n\r\nTile in Start se ferme pendant l’installation.",
    L"Une version plus récente est installée",L"La version %1 est installée. Ce programme installe la version %2 : il n’a rien changé.",
    L"Nouveautés",
    L"\u2022 Affichez le menu en plein écran ou dans une fenêtre redimensionnable.\r\n\r\n"
    L"\u2022 Suivez vos notifications, la lecture en cours et les widgets de Windows 11 sur vos tuiles.\r\n\r\n"
    L"\u2022 Laissez un groupe sans titre.",
    L"Certificat de Tile in Start",L"Windows ne connaît pas l’auteur de Tile in Start.",
    L"Pour installer Tile in Start, le certificat de son auteur doit être ajouté aux Personnes autorisées de cet ordinateur. Windows acceptera "
    L"ensuite tout paquet signé par lui.\r\n\r\nCette étape demande les droits d’administrateur.",
    L"Le certificat n’a pas été ajouté. Tile in Start n’est pas installé.",
    L"Installation en cours",L"Veuillez patienter pendant l’installation de Tile in Start.",L"Préparation du paquet…",L"Installation de la version %2…",L"Démarrage en arrière-plan…",
    L"Tile in Start est installé",
    L"La version %2 fonctionne en arrière-plan.\r\n\r\nCliquez sur Démarrer ou appuyez sur la touche Windows pour afficher vos tuiles.\r\n\r\n"
    L"Pour modifier les réglages, ouvrez le raccourci Tile in Start.",
    L"La version %2 est installée.\r\n\r\nPour l’activer, ouvrez Tile in Start depuis le menu Démarrer.",
    L"Installation interrompue",L"Windows n’a pas pu installer Tile in Start.",L"Ce programme d’installation est endommagé.",L"Code",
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
bool elevate(HWND owner) {
    wchar_t self[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,self,ARRAYSIZE(self));
    if (!length || length>=ARRAYSIZE(self)) return false;
    SHELLEXECUTEINFOW run{};
    run.cbSize=sizeof(run);
    run.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    run.hwnd=owner;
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
// Windows gives its progress, as a percentage, on a thread of its own.
Outcome install(const wstring& file,const std::function<void(unsigned)>& progress) {
    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Management::Deployment;
    try {
        const PackageManager manager;
        const auto operation=manager.AddPackageAsync(Uri{file},nullptr,DeploymentOptions::ForceApplicationShutdown);
        const HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!done) return {HRESULT_FROM_WIN32(GetLastError()),{}};
        if (progress) operation.Progress([&progress](const auto&,const DeploymentProgress& reached) {progress(reached.percentage);});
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
using Number=std::array<unsigned,4>;
Number numberOf(const wchar_t* text) {
    Number number{};
    swscanf_s(text,L"%u.%u.%u.%u",&number[0],&number[1],&number[2],&number[3]);
    return number;
}
struct Installed {
    wstring family;
    Number version{};
    wstring text() const {return std::to_wstring(version[0])+L"."+std::to_wstring(version[1])+L"."+std::to_wstring(version[2])+L"."+std::to_wstring(version[3]);}
};
std::optional<Installed> installed() {
    std::optional<Installed> found;
    try {
        for (const auto& package:winrt::Windows::Management::Deployment::PackageManager().FindPackagesForUser(L"")) {
            // Windows keeps the name as it was written when the package was first installed.
            const auto id=package.Id();
            if (CompareStringOrdinal(id.Name().c_str(),-1,PackageName,-1,TRUE)!=CSTR_EQUAL) continue;
            const auto version=id.Version();
            found=Installed{wstring(id.FamilyName()),{version.Major,version.Minor,version.Build,version.Revision}};
        }
    } catch (const winrt::hresult_error&) {return {};} // It is then installed as on a machine that has none.
    return found;
}
// Starts the installed application with these options, those of src\main.cpp.
bool start(const wchar_t* options) {
    const auto found=installed();
    winrt::com_ptr<IApplicationActivationManager> activation;
    if (!found || FAILED(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(activation.put())))) return false;
    DWORD process=0;
    return SUCCEEDED(activation->ActivateApplication((found->family+L"!"+ApplicationId).c_str(),options,AO_NONE,&process));
}
// What the application does now, to be found again after an update. It ends with its settings
// when its menu is not the one in use: without them, its menu is.
enum class Running : std::uint8_t {No,Menu,Settings};
Running running() {
    const HWND menu=FindWindowW(L"TileinStart.Menu",nullptr);
    if (!menu) return Running::No;
    struct Search {DWORD process=0;bool settings=false;} search;
    GetWindowThreadProcessId(menu,&search.process);
    EnumWindows([](HWND window,LPARAM at) -> BOOL {
        constexpr int tabs=1051; // STYLE_TABS in src\menu.h, which only the settings have.
        auto& wanted=*reinterpret_cast<Search*>(at);
        DWORD process=0;
        GetWindowThreadProcessId(window,&process);
        wanted.settings=process==wanted.process && IsWindowVisible(window) && GetDlgItem(window,tabs);
        return !wanted.settings;
    },reinterpret_cast<LPARAM>(&search));
    return search.settings?Running::Settings:Running::Menu;
}

// The window, page after page: what is to be done, the certificate when Windows does not trust
// it yet, the installation, then how it ended.
constexpr COLORREF Ink=RGB(0x20,0x25,0x2E),Faint=RGB(0x69,0x71,0x7C),Pale=RGB(0xF1,0xF2,0xF6),White=RGB(0xFF,0xFF,0xFF);
constexpr UINT Said=WM_APP+1,Reached=WM_APP+2,Ended=WM_APP+3; // From the thread of the installation.

class Window {
public:
    Window(const Texts& texts,const Certificate& trusted):text(texts),certificate(trusted),before(installed()) {}
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;
    ~Window() {
        if (worker.joinable()) worker.join();
        for (const HFONT font:fonts) if (font) DeleteObject(font);
        for (const HBRUSH brush:{pale,white}) if (brush) DeleteObject(brush);
        if (logo) DestroyIcon(logo);
    }
    Exit show(HINSTANCE instance) {
        const auto closed=DialogBoxParamW(instance,MAKEINTRESOURCEW(SETUP_DIALOG),nullptr,procedure,reinterpret_cast<LPARAM>(this));
        return closed<0?Failed:result;
    }

private:
    enum class Page : std::uint8_t {Welcome,Certificate,Work,End};
    const Texts& text;
    const Certificate& certificate;
    const std::optional<Installed> before;
    HWND window=nullptr;
    Page page=Page::Welcome;
    Exit result=Declined;
    Outcome outcome;      // Written by the thread of the installation, read once it has ended.
    bool active=false;    // The same.
    std::thread worker;
    std::array<HFONT,3> fonts{};
    HBRUSH pale=CreateSolidBrush(Pale),white=CreateSolidBrush(White);
    HICON logo=nullptr;

    HWND item(int id) const {return GetDlgItem(window,id);}
    // A text with its versions.
    wstring fill(const wchar_t* pattern) const {
        wstring filled=pattern;
        const auto put=[&](const wchar_t* mark,const wstring& value) {
            for (size_t at=0;(at=filled.find(mark,at))!=wstring::npos;at+=value.size()) filled.replace(at,wcslen(mark),value);
        };
        put(L"%1",before?before->text():wstring());
        put(L"%2",Version);
        return filled;
    }
    void say(int id,const wchar_t* pattern) const {SetWindowTextW(item(id),fill(pattern).c_str());}
    void add(const wstring& line) const {
        const HWND details=item(SETUP_DETAILS);
        const int end=GetWindowTextLengthW(details);
        SendMessageW(details,EM_SETSEL,static_cast<WPARAM>(end),end);
        SendMessageW(details,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(((end?L"\r\n":L"")+line).c_str()));
    }
    const wchar_t* action() const {return !before?text.install:before->version==numberOf(Version)?text.again:text.update;}
    bool isNewer() const {return before && before->version>numberOf(Version);}

    void shape() {
        const HDC screen=GetDC(window);
        const int dpi=GetDeviceCaps(screen,LOGPIXELSY);
        ReleaseDC(window,screen);
        const auto font=[&](int id,int points,int weight,const wchar_t* face) {
            const HFONT made=CreateFontW(-MulDiv(points,dpi,72),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face);
            SendMessageW(item(id),WM_SETFONT,reinterpret_cast<WPARAM>(made),FALSE);
            return made;
        };
        fonts={font(SETUP_NAME,16,FW_SEMIBOLD,L"Segoe UI"),font(SETUP_CAPTION,9,FW_NORMAL,L"Segoe UI"),font(SETUP_HEADING,14,FW_BOLD,L"MS Shell Dlg")};
        const HINSTANCE instance=GetModuleHandleW(nullptr);
        const int size=MulDiv(118,dpi,96);
        if (SUCCEEDED(LoadIconWithScaleDown(instance,MAKEINTRESOURCEW(1),size,size,&logo))) SendMessageW(item(SETUP_LOGO),STM_SETIMAGE,IMAGE_ICON,reinterpret_cast<LPARAM>(logo));
        for (const WPARAM which:{ICON_BIG,ICON_SMALL}) SendMessageW(window,WM_SETICON,which,reinterpret_cast<LPARAM>(LoadIconW(instance,MAKEINTRESOURCEW(1))));
        SetWindowTextW(window,text.title);
        say(SETUP_CAPTION,text.caption);
        say(SETUP_VERSION,L"Tile in Start %2 (x64)");
        say(SETUP_ONCE,text.once);
        say(SETUP_ALWAYS,text.always);
        say(SETUP_NEWS_TITLE,text.newsTitle);
        say(SETUP_NEWS,text.news);
        say(SETUP_BACK,text.back);
        CheckDlgButton(window,SETUP_ONCE,BST_CHECKED);
    }
    // One page: its two titles, what it shows of the window, its buttons.
    void turn(Page to,const wchar_t* heading,const wchar_t* subheading,std::initializer_list<int> shown,const wchar_t* go,const wchar_t* leave) {
        page=to;
        say(SETUP_HEADING,heading);
        say(SETUP_SUBHEADING,subheading);
        for (const int id:{SETUP_BODY,SETUP_ONCE,SETUP_ALWAYS,SETUP_NEWS_TITLE,SETUP_NEWS,SETUP_STATUS,SETUP_PROGRESS,SETUP_DETAILS}) {
            bool wanted=false;
            for (const int one:shown) wanted=wanted || one==id;
            ShowWindow(item(id),wanted?SW_SHOWNA:SW_HIDE);
        }
        ShowWindow(item(SETUP_BACK),to==Page::Certificate?SW_SHOWNA:SW_HIDE);
        say(IDOK,go);
        say(IDCANCEL,leave);
        SendMessageW(item(IDOK),BCM_SETSHIELD,0,to==Page::Certificate);
        const bool busy=to==Page::Work;
        for (const int id:{IDOK,IDCANCEL}) EnableWindow(item(id),!busy);
        if (to==Page::End) {
            // The button that is left stands at the end of the row.
            RECT place{};
            GetWindowRect(item(IDCANCEL),&place);
            MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&place),2);
            ShowWindow(item(IDCANCEL),SW_HIDE);
            SetWindowPos(item(IDOK),nullptr,place.left,place.top,0,0,SWP_NOSIZE|SWP_NOZORDER);
        }
        if (!busy) SendMessageW(window,WM_NEXTDLGCTL,reinterpret_cast<WPARAM>(item(IDOK)),TRUE);
    }
    void welcome() {
        const wchar_t* go=TrustedPeople(false).holds(certificate)?action():text.next;
        if (isNewer()) {
            result=Failed;
            say(SETUP_BODY,text.newer);
            turn(Page::End,text.newerTitle,L"",{SETUP_BODY},text.close,text.cancel);
        } else if (before) {
            const bool same=before->version==numberOf(Version);
            say(SETUP_BODY,text.kept);
            turn(Page::Welcome,same?text.againTitle:text.updateTitle,same?text.already:text.replaces,{SETUP_BODY,SETUP_NEWS_TITLE,SETUP_NEWS},go,text.cancel);
        } else turn(Page::Welcome,text.installTitle,text.when,{SETUP_ONCE,SETUP_ALWAYS,SETUP_NEWS_TITLE,SETUP_NEWS},go,text.cancel);
    }
    void trust() {
        say(SETUP_BODY,(wstring(text.needed)+L"\r\n\r\n"+certificate.subject()+L"\r\nSHA-1 "+certificate.thumbprint()).c_str());
        turn(Page::Certificate,text.trustTitle,text.unknown,{SETUP_BODY},action(),text.cancel);
    }
    void work() {
        // A first installation does what was chosen. After an update, the application is as it was.
        const Running now=running();
        const wchar_t* options=before?(now==Running::Menu?L"--hidden":now==Running::Settings?L"":nullptr):
                               IsDlgButtonChecked(window,SETUP_ALWAYS)?L"--hidden --sign-in":L"--hidden";
        turn(Page::Work,text.workTitle,text.wait,{SETUP_STATUS,SETUP_PROGRESS,SETUP_DETAILS},action(),text.cancel);
        worker=std::thread([this,options] {
            winrt::init_apartment();
            const auto tell=[this](const wchar_t* line) {PostMessageW(window,Said,0,reinterpret_cast<LPARAM>(line));};
            tell(text.preparing);
            const wstring file=unpack(carried(PackageResource));
            if (file.empty()) outcome={E_FAIL,text.broken};
            else {
                tell(text.installing);
                outcome=install(file,[this](unsigned percent) {PostMessageW(window,Reached,percent,0);});
                DeleteFileW(file.c_str());
            }
            if (SUCCEEDED(outcome.code) && options) {
                if (*options) tell(text.starting);
                active=start(options) && *options;
            }
            PostMessageW(window,Ended,0,0);
            winrt::uninit_apartment();
        });
    }
    void end() {
        worker.join();
        if (SUCCEEDED(outcome.code)) {
            result=Done;
            say(SETUP_BODY,active?text.active:text.inactive);
            turn(Page::End,text.doneTitle,L"",{SETUP_BODY},text.finish,text.cancel);
            return;
        }
        result=Failed;
        wchar_t code[16]{};
        swprintf_s(code,L"0x%08X",static_cast<unsigned>(outcome.code));
        // Windows ends the lines of its texts in more than one way.
        wstring said;
        for (const wchar_t c:outcome.text) if (c==L'\n') said+=L"\r\n"; else if (c!=L'\r') said+=c;
        if (!said.empty()) add(said);
        add(wstring(text.code)+L" "+code);
        say(SETUP_STATUS,L"");
        SendMessageW(item(SETUP_PROGRESS),PBM_SETSTATE,PBST_ERROR,0);
        turn(Page::End,text.failedTitle,text.notInstalled,{SETUP_STATUS,SETUP_PROGRESS,SETUP_DETAILS},text.close,text.cancel);
    }
    void press(int id) {
        if (page==Page::Work) return;
        if (id==IDCANCEL || (id==IDOK && page==Page::End)) EndDialog(window,0);
        else if (id==SETUP_BACK) welcome();
        else if (id==IDOK && page==Page::Welcome && !TrustedPeople(false).holds(certificate)) trust();
        else if (id==IDOK && page==Page::Certificate && (!elevate(window) || !TrustedPeople(false).holds(certificate)))
            MessageBoxW(window,text.notAdded,text.title,MB_ICONERROR);
        else if (id==IDOK) work();
    }
    INT_PTR colour(HDC context,int id) const {
        const bool side=id==SETUP_LOGO || id==SETUP_NAME || id==SETUP_CAPTION || id==SETUP_VERSION;
        SetTextColor(context,id==SETUP_CAPTION || id==SETUP_VERSION?Faint:Ink);
        SetBkColor(context,side?Pale:White);
        return reinterpret_cast<INT_PTR>(side?pale:white);
    }
    INT_PTR handle(UINT message,WPARAM wp,LPARAM lp) {
        switch (message) {
        case WM_INITDIALOG:
            shape();
            welcome();
            return FALSE; // The page has chosen its button.
        case WM_CTLCOLORDLG: case WM_CTLCOLORBTN:
            return reinterpret_cast<INT_PTR>(pale);
        case WM_CTLCOLORSTATIC:
            return colour(reinterpret_cast<HDC>(wp),GetDlgCtrlID(reinterpret_cast<HWND>(lp)));
        case WM_COMMAND:
            if (HIWORD(wp)==BN_CLICKED) press(LOWORD(wp));
            return TRUE;
        case Said: {
            const auto* line=reinterpret_cast<const wchar_t*>(lp);
            say(SETUP_STATUS,line);
            add(fill(line));
            return TRUE;
        }
        case Reached:
            SendMessageW(item(SETUP_PROGRESS),PBM_SETPOS,wp,0);
            return TRUE;
        case Ended:
            end();
            return TRUE;
        default:
            return FALSE;
        }
    }
    static INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
        if (message==WM_INITDIALOG) {
            SetWindowLongPtrW(window,DWLP_USER,lp);
            reinterpret_cast<Window*>(lp)->window=window;
        }
        auto* self=reinterpret_cast<Window*>(GetWindowLongPtrW(window,DWLP_USER));
        return self?self->handle(message,wp,lp):FALSE;
    }
};
// Without a window.
Exit quietly(const Certificate& certificate) {
    if (!TrustedPeople(false).holds(certificate)) return NotTrusted;
    winrt::init_apartment();
    const wstring file=unpack(carried(PackageResource));
    if (file.empty()) return Failed;
    const Outcome outcome=install(file,{});
    DeleteFileW(file.c_str());
    return SUCCEEDED(outcome.code)?Done:Failed;
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR arguments,int) {
    const wstring line=arguments?arguments:L"";
    const bool quiet=line.find(L"--quiet")!=wstring::npos;
    const Texts& text=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_FRENCH?French:English;
    const Certificate certificate(carried(CertificateResource));
    if (line.find(L"--trust")!=wstring::npos) return certificate.context && TrustedPeople(true).add(certificate)?Done:Failed;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    if (!certificate.context) {
        if (!quiet) MessageBoxW(nullptr,text.broken,text.title,MB_ICONERROR|MB_SETFOREGROUND);
        return Failed;
    }
    if (quiet) return quietly(certificate);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    const INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    return Window(text,certificate).show(instance);
}
