// Checks that the widget service of this computer still answers src\widgets.cpp. Microsoft does not
// document it, so that an update of Windows or of one of its components can change it. Nothing is
// simulated: the widgets are those of the applications of this computer.
//
// The service only answers a package. Run-WidgetTests.ps1 installs the one of Tile in Start and
// runs this program with its identity.
//
//   widget_tests.exe <report>
//   widget_tests.exe --unelevated <command>
//
// The last line of the report is the verdict: "PASS", or "FAIL" or "NOT TESTED" and the reason.
// The second form runs a command without administrator rights. A runner gives them to everything
// it starts, and Windows hides the widget service from the programs that have them.
#include "../../src/widgets.h"
#include <wil/token_helpers.h> // Before appmodel.h, for which it otherwise expects a newer SDK.
#include "../../src/widgets.cpp"
#include <aclapi.h>
#include <atomic>
#include <chrono>
#include <fstream>

namespace {
using namespace tis;
using namespace tis::widgets;
using namespace std::chrono_literals;

std::ofstream& report() {
    static std::ofstream file;
    return file;
}
std::mutex writing;
std::atomic<int> unread=0; // Cards that src\card.cpp cannot read.

void say(const wstring& line) {
    const std::lock_guard lock(writing);
    report()<<winrt::to_string(line)<<"\n"<<std::flush;
}
void expect(bool condition,const wchar_t* what) {if (!condition) throw std::runtime_error(winrt::to_string(what));}

// Handles the messages until the condition holds, or until the time has passed.
template<class Condition> bool wait(std::chrono::seconds most,Condition holds) {
    const auto end=std::chrono::steady_clock::now()+most;
    while (!holds()) {
        if (std::chrono::steady_clock::now()>=end) return false;
        MsgWaitForMultipleObjects(0,nullptr,FALSE,50,QS_ALLINPUT);
        MSG message;
        while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&message);
    }
    return true;
}
constexpr UINT changed=WM_APP;
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if (message!=changed) return DefWindowProcW(window,message,wp,lp);
    take();
    return 0;
}

// The widgets that Windows keeps for this program, as another start of it finds them.
struct Kept {
    wstring definition;
    int size=0;
};
std::map<wstring,Kept> kept() {
    ComPtr<IUnknown> object;
    ComPtr<IWidgetHost> host;
    check_hresult(CoCreateInstance(hostClass,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&object)));
    check_hresult(object.As(&host));
    check_hresult(host->put_HostContext(Make<Context>().Get()));
    std::map<wstring,Kept> found;
    for (const auto& widget:all(host.Get(),&IWidgetHost::GetWidgets)) {
        if (!widget) continue;
        ComPtr<IAsyncOperation<WidgetSize>> operation;
        check_hresult(widget->GetSizeAsync(&operation));
        finish<IAsyncOperationCompletedHandler<WidgetSize>>(operation.Get());
        WidgetSize size{};
        check_hresult(operation->GetResults(&size));
        found[text(widget.Get(),&IWidget::get_Id)]={text(widget.Get(),&IWidget::get_DefinitionId),static_cast<int>(size)};
    }
    return found;
}
// Gives them all back to Windows.
void clean() {
    Host().follow({});
    expect(kept().empty(),L"Windows keeps widgets that were given back");
}

// How many pixels the card changes on a plain ground.
int drawn(const cards::Card& card) {
    constexpr int across=static_cast<int>(width);
    const int height=static_cast<int>(card.height);
    Gdiplus::Bitmap image(across,height,PixelFormat32bppARGB);
    const Gdiplus::Color ground(255,32,32,32);
    {
        Gdiplus::Graphics graphics(&image);
        graphics.Clear(ground);
        cards::draw(graphics,card,{0,0,width,static_cast<float>(height)});
    }
    int count=0;
    for (int y=0;y<height;++y) for (int x=0;x<across;++x) {
        Gdiplus::Color pixel;
        image.GetPixel(x,y,&pixel);
        count+=pixel.GetValue()!=ground.GetValue();
    }
    return count;
}

void run() {
    // What an interrupted run has left would be mistaken for the widgets of this one.
    check_hresult(stopping.create(wil::EventOptions::ManualReset));
    clean();

    // From here on, as the menu does.
    available();
    expect(listed.wait(60000),L"the widget service does not answer");
    // The service finds the applications little by little when it has just been installed. The menu
    // reads them again each time it opens.
    for (int tries=0;tries<60 && !available();++tries) Sleep(1000);
    const auto all=offers();
    say(std::to_wstring(all.size())+L" widgets offered");
    expect(!all.empty(),L"no widget is offered");
    std::set<Choice> middle,least;
    for (const auto& offer:all) {
        middle.insert({offer.id,1,false});
        least.insert({offer.id,0,false});
    }
    show(middle);
    const auto given=[&](const std::set<Choice>& choices) {
        return static_cast<size_t>(std::count_if(choices.begin(),choices.end(),[](const Choice& each) {return card(each)!=nullptr;}));
    };
    expect(wait(90s,[&] {return given(middle)>0;}),L"no widget gives its card");
    // An application can refuse its widget, or have nothing to show: it does not stop the others.
    wait(15s,[&] {return given(middle)==middle.size();});
    int blank=0,pages=0,icons=0;
    for (const auto& offer:all) {
        const auto shown=card({offer.id,1,false});
        const int pixels=shown?drawn(*shown):0;
        const bool page=shown && !cards::link(shown->body).empty();
        blank+=shown && pixels<500;
        pages+=page;
        const bool icon=picture(newTile({widgetPrefix+offer.id,offer.name,{}}))!=nullptr;
        icons+=icon;
        wstring sizes;
        for (const int size:offer.sizes) sizes+=L" "+std::to_wstring(size);
        expect(!sizes.empty(),L"a widget has no size");
        say(L"  "+offer.name+L": sizes"+sizes+(icon?L", icon":L", no icon")+(shown?L", card, "+std::to_wstring(pixels)+L" pixels"+(page?L", page":L""):L", no card")+L"\t"+offer.id);
    }
    const auto readable=given(middle);
    say(std::to_wstring(readable)+L" cards, "+std::to_wstring(pages)+L" that open a page, "+std::to_wstring(icons)+L" icons");
    expect(icons>0,L"no widget has an icon in its package");
    expect(!unread,L"a card cannot be read");
    expect(static_cast<size_t>(blank)<readable,L"every card is drawn blank");

    show(least);
    expect(wait(60s,[&] {return given(least)>0;}),L"no widget gives its small card");
    stop();
    stopping.ResetEvent(); // What follows waits for Windows again.
    const auto left=kept();
    say(std::to_wstring(left.size())+L" widgets kept by Windows");
    std::set<wstring> definitions;
    for (const auto& [id,one]:left) definitions.insert(one.definition);
    expect(!left.empty() && definitions.size()==left.size(),L"Windows does not keep one widget for each");
    expect(std::any_of(left.begin(),left.end(),[](const auto& each) {return !each.second.size;}),L"no widget has become small");

    // The next start finds the same ones.
    std::set<Choice> same;
    for (const auto& id:definitions) same.insert({id,0,false});
    Host host;
    host.follow(same);
    const auto after=kept();
    expect(after.size()==left.size() && std::equal(left.begin(),left.end(),after.begin(),[](const auto& a,const auto& b) {return a.first==b.first;}),
           L"the next start does not find the same widgets");
    // Their applications send new contents for the new size.
    updated.ResetEvent();
    host.follow(middle);
    expect(updated.wait(30000),L"Windows does not tell that a widget has changed");
    host.leave();
    clean();
}

// Gives the exit code of the command, which shares the console of this program.
DWORD runUnelevated(wstring command) {
    wil::unique_handle own,less;
    winrt::check_bool(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_ASSIGN_PRIMARY|TOKEN_ADJUST_DEFAULT,&own));
    winrt::check_bool(CreateRestrictedToken(own.get(),LUA_TOKEN,0,nullptr,0,nullptr,0,nullptr,&less));
    std::array<BYTE,SECURITY_MAX_SID_SIZE> level{};
    DWORD size=SECURITY_MAX_SID_SIZE;
    winrt::check_bool(CreateWellKnownSid(WinMediumLabelSid,nullptr,level.data(),&size));
    TOKEN_MANDATORY_LABEL label{{level.data(),SE_GROUP_INTEGRITY}};
    winrt::check_bool(SetTokenInformation(less.get(),TokenIntegrityLevel,&label,sizeof(label)+size));
    // What the command creates would otherwise only be open to administrators, not to itself.
    wil::unique_tokeninfo_ptr<TOKEN_USER> user;
    wil::unique_tokeninfo_ptr<TOKEN_DEFAULT_DACL> former;
    check_hresult(wil::get_token_information_nothrow(user,own.get()));
    check_hresult(wil::get_token_information_nothrow(former,own.get()));
    EXPLICIT_ACCESSW access{GENERIC_ALL,GRANT_ACCESS,NO_INHERITANCE,{}};
    BuildTrusteeWithSidW(&access.Trustee,user->User.Sid);
    wil::unique_hlocal_ptr<ACL> list;
    winrt::check_win32(SetEntriesInAclW(1,&access,former->DefaultDacl,wil::out_param(list)));
    TOKEN_DEFAULT_DACL usual{list.get()};
    winrt::check_bool(SetTokenInformation(less.get(),TokenDefaultDacl,&usual,sizeof(usual)));
    STARTUPINFOW start{};
    start.cb=sizeof(start);
    wil::unique_process_information process;
    winrt::check_bool(CreateProcessAsUserW(less.get(),nullptr,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&process));
    WaitForSingleObject(process.hProcess,60000);
    DWORD code=0;
    winrt::check_bool(GetExitCodeProcess(process.hProcess,&code));
    return code;
}
}
void tis::trace(const wstring& line) {
    if (line.rfind(L"widget-unread",0)==0) ++unread;
    say(L"  "+line);
}

int wmain(int argc,wchar_t** argv) {
    if (argc==3 && same(argv[1],L"--unelevated")) {
        try {return static_cast<int>(runUnelevated(argv[2]));}
        catch (const winrt::hresult_error& error) {return error.code();}
    }
    if (argc!=2) return 2;
    report().open(argv[1],std::ios::binary);
    if (!report()) return 2;
    TOKEN_ELEVATION rights{};
    if (FAILED(wil::get_token_information_nothrow(&rights)) || rights.TokenIsElevated) {
        say(L"NOT TESTED: the program has administrator rights.");
        return 2;
    }
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 2;
    ULONG_PTR token=0;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 2;
    WNDCLASSW type{};
    type.lpfnWndProc=procedure;
    type.hInstance=GetModuleHandleW(nullptr);
    type.lpszClassName=L"TileinStart.WidgetTests";
    RegisterClassW(&type);
    const HWND window=CreateWindowExW(0,type.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,type.hInstance,nullptr);
    watch(window,changed);
    std::string failure;
    try {run();}
    catch (const winrt::hresult_error& error) {
        char code[32];
        sprintf_s(code,"error 0x%08X: ",static_cast<unsigned>(error.code()));
        failure=code+winrt::to_string(error.message());
    }
    catch (const std::exception& error) {failure=error.what();}
    if (!failure.empty()) {
        // The machine is left as it was, when Windows still answers.
        stop();
        stopping.ResetEvent();
        try {Host().follow({});} catch (const winrt::hresult_error&) {say(L"The widgets could not be given back.");}
    }
    say(failure.empty()?L"PASS":L"FAIL "+wstring(winrt::to_hstring(failure)));
    cards::releaseFonts();
    Gdiplus::GdiplusShutdown(token);
    return failure.empty()?0:1;
}
