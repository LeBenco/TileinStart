#include "widgets.h"
#include "download.h"
#include "icon_core.h"
#include "update.h"
#include "waiting.h"
#include <roapi.h>
#include <appmodel.h>
#include <widgets_host.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>
#include <mutex>

namespace tis::widgets {
namespace {
using namespace ABI::Microsoft::Windows::Widgets::Hosts;
using namespace Microsoft::WRL;
using ABI::Microsoft::Windows::Widgets::WidgetSize;
using ABI::Windows::Foundation::IAsyncAction;
using ABI::Windows::Foundation::IAsyncActionCompletedHandler;
using ABI::Windows::Foundation::IAsyncOperation;
using ABI::Windows::Foundation::IAsyncOperationCompletedHandler;
using ABI::Windows::Foundation::ITypedEventHandler;
using Wrappers::HString;
using Wrappers::HStringReference;
using winrt::check_hresult;
// The objects of the widget service.
constexpr GUID hostClass{0x297fdbde,0x595d,0x4083,{0x82,0xb1,0x76,0x8b,0xee,0x65,0xf6,0xc9}},
               catalogClass{0x3e11df0f,0x42eb,0x4747,{0x9a,0x35,0x80,0x2d,0x98,0xb5,0xbc,0xf0}};
constexpr wchar_t hostName[]=L"{0AEA15BE-1A7E-4030-9AA9-699D10C8A5B7}"; // Windows keeps the widgets of this program under it.
constexpr std::uint64_t largestPicture=8ull*1024*1024;

using Cards=std::map<Choice,std::shared_ptr<const cards::Card>>;
struct Demand {
    bool open=false;
    std::set<Choice> choices;
    bool list=true; // Reads the offers. Always done first, so that they do not wait for the cards.
};
std::mutex gate;
Demand demand;         // These three are under the gate.
Cards published;
vector<Offer> offered;
HWND watcher=nullptr;  // These belong to the interface thread.
UINT notice=0;
Cards current;
std::thread worker;
wil::unique_event_nothrow stopping,wake,updated,listed;

wstring text(const HString& string) {
    UINT32 length=0;
    const wchar_t* letters=string.GetRawBuffer(&length);
    return {letters,length};
}
template<class Owner> wstring text(Owner* owner,HRESULT (STDMETHODCALLTYPE Owner::*get)(HSTRING*)) {
    HString value;
    check_hresult((owner->*get)(value.GetAddressOf()));
    return text(value);
}
template<class Owner,class Item> vector<ComPtr<Item>> all(Owner* owner,HRESULT (STDMETHODCALLTYPE Owner::*get)(unsigned*,Item***)) {
    unsigned count=0;
    Item** items=nullptr;
    check_hresult((owner->*get)(&count,&items));
    vector<ComPtr<Item>> result(count);
    for (unsigned i=0;i<count;++i) result[i].Attach(items[i]);
    CoTaskMemFree(static_cast<void*>(items));
    return result;
}
// Waits for the end of an operation, and throws unless it has succeeded.
template<class Handler,class Operation> void finish(Operation* operation) {
    ComPtr<IAsyncInfo> info;
    check_hresult(operation->QueryInterface(IID_PPV_ARGS(&info)));
    const bool done=ended(stopping.get(),[&](std::function<void()> tell) {
        const auto handler=Callback<Implements<RuntimeClassFlags<ClassicCom>,Handler,FtmBase>>([tell=std::move(tell)](auto*,AsyncStatus) {
            tell();
            return S_OK;
        });
        check_hresult(operation->put_Completed(handler.Get()));
    });
    if (!done) {
        info->Cancel();
        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    HRESULT error=S_OK;
    check_hresult(info->get_ErrorCode(&error));
    check_hresult(error);
}
void finish(IAsyncAction* action) {finish<IAsyncActionCompletedHandler>(action);}
wstring answer(IWidget* widget,HRESULT (STDMETHODCALLTYPE IWidget::*ask)(IAsyncOperation<HSTRING>**)) {
    ComPtr<IAsyncOperation<HSTRING>> operation;
    check_hresult((widget->*ask)(&operation));
    finish<IAsyncOperationCompletedHandler<HSTRING>>(operation.Get());
    HString value;
    check_hresult(operation->GetResults(value.GetAddressOf()));
    return text(value);
}
class Context : public RuntimeClass<RuntimeClassFlags<WinRt>,IWidgetHostContext,FtmBase> {
    InspectableClass(L"TileinStart.WidgetHostContext",BaseTrust)
public:
    IFACEMETHODIMP get_Id(HSTRING* id) noexcept override {return WindowsCreateString(hostName,ARRAYSIZE(hostName)-1,id);}
};
vector<ComPtr<IWidgetDefinition>> definitions() {
    // The service only gives this interface once it has given the object.
    ComPtr<IUnknown> object;
    ComPtr<IWidgetCatalog> catalog;
    check_hresult(CoCreateInstance(catalogClass,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&object)));
    check_hresult(object.As(&catalog));
    return all(catalog.Get(),&IWidgetCatalog::GetWidgetDefinitions);
}
// The board of Windows draws these widgets itself. Its service refuses them to any other program.
bool reserved(const wstring& id) {return id.find(L"!!PeregrineWidgets!!")!=wstring::npos;}
vector<int> sizesOf(IWidgetDefinition* definition) {
    std::set<int> sizes;
    for (const auto& capability:all(definition,&IWidgetDefinition::GetWidgetCapabilities)) {
        WidgetSize size{};
        check_hresult(capability->get_Size(&size));
        sizes.insert(std::clamp(static_cast<int>(size),0,static_cast<int>(heights.size())-1));
    }
    return {sizes.begin(),sizes.end()};
}
// By name. When two have the same, the name of their application follows.
vector<Offer> readOffers() {
    vector<Offer> all;
    vector<wstring> providers;
    std::map<wstring,int,Insensitive> uses;
    for (const auto& definition:definitions()) {
        auto id=text(definition.Get(),&IWidgetDefinition::get_Id);
        if (reserved(id)) continue;
        ComPtr<IWidgetProviderDefinition> provider;
        check_hresult(definition->get_ProviderDefinition(&provider));
        all.push_back({std::move(id),text(definition.Get(),&IWidgetDefinition::get_DisplayTitle),sizesOf(definition.Get())});
        providers.push_back(text(provider.Get(),&IWidgetProviderDefinition::get_DisplayName));
        ++uses[all.back().name];
    }
    for (size_t i=0;i<all.size();++i) if (uses[all[i].name]>1 && !providers[i].empty() && !same(providers[i],all[i].name)) all[i].name+=L" ("+providers[i]+L")";
    std::sort(all.begin(),all.end(),[](const Offer& a,const Offer& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT,LINGUISTIC_IGNORECASE,a.name.c_str(),-1,b.name.c_str(),-1,nullptr,nullptr,0)==CSTR_LESS_THAN;
    });
    return all;
}

// The widgets that Windows keeps for this program. It keeps them from one start to the next.
class Host {
public:
    struct Shown {
        wstring id;
        int size=0;
        ComPtr<IWidget> widget;
        EventRegistrationToken token{};
        wstring pattern,data;
    };
    Host()=default;
    Host(const Host&)=delete;
    Host& operator=(const Host&)=delete;
    ~Host() {leave();}
    // Creates, resizes and deletes them until they are those of the tiles, then reads them.
    void follow(const std::set<Choice>& choices) {
        connect();
        std::set<std::pair<wstring,int>> wanted;
        for (const auto& choice:choices) if (const auto size=fitting(choice)) wanted.insert({choice.id,*size});
        vector<Shown> kept,rest;
        for (auto& one:shown) (wanted.erase({one.id,one.size})?kept:rest).push_back(std::move(one));
        for (auto& one:rest) {
            const auto other=std::find_if(wanted.begin(),wanted.end(),[&](const auto& each) {return each.first==one.id;});
            ComPtr<IAsyncAction> action;
            if (other==wanted.end()) {
                forget(one);
                check_hresult(one.widget->DeleteAsync(&action));
                finish(action.Get());
                continue;
            }
            one.size=other->second;
            wanted.erase(other);
            check_hresult(one.widget->SetSizeAsync(static_cast<WidgetSize>(one.size),&action));
            finish(action.Get());
            kept.push_back(std::move(one));
        }
        shown=std::move(kept);
        for (const auto& [id,size]:wanted) {
            // An application that refuses its widget does not stop the others.
            try {
                ComPtr<IAsyncOperation<Widget*>> operation;
                check_hresult(host->CreateWidgetAsync(HStringReference(id.c_str()).Get(),static_cast<WidgetSize>(size),&operation));
                finish<IAsyncOperationCompletedHandler<Widget*>>(operation.Get());
                Shown one{id,size,{},{},{},{}};
                check_hresult(operation->GetResults(&one.widget));
                if (one.widget) add(std::move(one));
            } catch (const winrt::hresult_error& error) {trace(L"widget-refused\t"+id+L"\t"+std::to_wstring(error.code()));}
        }
        for (auto& one:shown) {
            one.pattern=answer(one.widget.Get(),&IWidget::GetCardTemplateAsync);
            one.data=answer(one.widget.Get(),&IWidget::GetCardDataAsync);
        }
    }
    // The widget of a tile. Its contents are empty until its application has sent them.
    const Shown* find(const Choice& choice) const {
        const auto size=fitting(choice);
        for (const auto& one:shown) if (size && one.id==choice.id && one.size==*size) return &one;
        return nullptr;
    }
    // Windows keeps the widgets, but nothing here listens to them any more.
    void leave() {
        for (auto& one:shown) forget(one);
        shown.clear();
        sizes.clear();
        host.Reset();
    }
private:
    void connect() {
        if (host) return;
        sizes.clear();
        for (const auto& definition:definitions()) sizes[text(definition.Get(),&IWidgetDefinition::get_Id)]=sizesOf(definition.Get());
        ComPtr<IUnknown> object;
        ComPtr<IWidgetHost> service;
        check_hresult(CoCreateInstance(hostClass,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&object)));
        check_hresult(object.As(&service));
        check_hresult(service->put_HostContext(Make<Context>().Get()));
        for (auto& widget:all(service.Get(),&IWidgetHost::GetWidgets)) {
            if (!widget) continue;
            ComPtr<IAsyncOperation<WidgetSize>> operation;
            check_hresult(widget->GetSizeAsync(&operation));
            finish<IAsyncOperationCompletedHandler<WidgetSize>>(operation.Get());
            WidgetSize size{};
            check_hresult(operation->GetResults(&size));
            const auto id=text(widget.Get(),&IWidget::get_DefinitionId);
            add({id,static_cast<int>(size),std::move(widget),{},{},{}});
        }
        host=std::move(service);
    }
    void add(Shown one) {
        const auto handler=Callback<Implements<RuntimeClassFlags<ClassicCom>,ITypedEventHandler<Widget*,WidgetUpdatedEventArgs*>,FtmBase>>([](IWidget*,IWidgetUpdatedEventArgs*) {
            updated.SetEvent();
            return S_OK;
        });
        check_hresult(one.widget->add_WidgetUpdated(handler.Get(),&one.token));
        shown.push_back(std::move(one));
    }
    static void forget(const Shown& one) {one.widget->remove_WidgetUpdated(one.token);}
    // Nothing for an unknown widget.
    std::optional<int> fitting(const Choice& choice) const {
        const auto known=sizes.find(choice.id);
        if (known==sizes.end() || known->second.empty()) return {};
        return nearest(known->second,choice.size);
    }
    ComPtr<IWidgetHost> host;
    std::map<wstring,vector<int>> sizes; // Of every widget of this computer.
    vector<Shown> shown;
};

// The cards as they were last read. Only what has changed is read again.
class Album {
public:
    // False when nothing has changed.
    bool update(const Host& host,const std::set<Choice>& choices) {
        bool changed=false;
        for (auto it=pages.begin();it!=pages.end();) {
            if (choices.count(it->first) && host.find(it->first)) ++it;
            else {
                it=pages.erase(it);
                changed=true;
            }
        }
        for (const auto& choice:choices) {
            const auto* shown=host.find(choice);
            if (!shown || shown->pattern.empty()) continue;
            auto& page=pages[choice];
            if (page.complete && page.pattern==shown->pattern && page.data==shown->data) continue;
            page.pattern=shown->pattern;
            page.data=shown->data;
            read(page,choice,shown->size);
            changed=true;
        }
        return changed;
    }
    Cards cards() const {
        Cards all;
        for (const auto& [choice,page]:pages) if (page.card) all[choice]=page.card;
        return all;
    }
private:
    struct Page {
        wstring pattern,data;
        std::shared_ptr<const cards::Card> card;
        bool complete=false; // Every picture has come.
    };
    void read(Page& page,const Choice& choice,int size) {
        const auto former=page.card;
        page.card.reset();
        page.complete=true;
        try {
            auto card=std::make_shared<cards::Card>();
            card->body=cards::read(page.pattern,page.data,{choice.light,size});
            card->height=heights.at(static_cast<size_t>(size));
            card->light=choice.light;
            for (const auto& address:cards::addresses(card->body)) {
                if (auto image=known(former,address)) card->pictures[address]=std::move(*image);
                else page.complete=false;
            }
            page.card=std::move(card);
        }
        catch (const winrt::hresult_error& error) {trace(L"widget-unread\t"+choice.id+L"\t"+std::to_wstring(error.code()));}
    }
    // A picture of a card, or a new one. An empty one cannot be shown and is not asked for again.
    // Nothing when it has not come.
    std::optional<Picture> known(const std::shared_ptr<const cards::Card>& former,const wstring& address) const {
        vector<const cards::Card*> read{former.get()};
        for (const auto& [choice,page]:pages) read.push_back(page.card.get());
        for (const auto* card:read) if (card)
            if (const auto found=card->pictures.find(address);found!=card->pictures.end()) return found->second;
        return load(address);
    }
    static std::optional<Picture> load(const wstring& address) {
        constexpr std::wstring_view web=L"https://",inside=L"data:image/",base64=L";base64,";
        std::string file;
        if (address.compare(0,web.size(),web)==0) {
            if (const DWORD error=download::fetch(stopping.get(),address,largestPicture,file)) {
                trace(L"widget-picture\t"+std::to_wstring(error));
                return {};
            }
        } else if (address.compare(0,inside.size(),inside)==0) {
            const auto start=address.find(base64);
            if (start==wstring::npos) return Picture{};
            const auto bytes=winrt::Windows::Security::Cryptography::CryptographicBuffer::DecodeFromBase64String(address.substr(start+base64.size()));
            file.assign(reinterpret_cast<const char*>(bytes.data()),bytes.Length());
        }
        return file.empty()?Picture{}:picture(file);
    }
    std::map<Choice,Page> pages;
};

void work() {
    const auto apartment=RoInitialize(RO_INIT_MULTITHREADED);
    {
        Host host;
        Album album;
        const HANDLE events[]={stopping.get(),wake.get(),updated.get()};
        for (;;) {
            const auto which=WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,INFINITE);
            if (which!=WAIT_OBJECT_0+1 && which!=WAIT_OBJECT_0+2) break;
            Demand now;
            {
                const std::lock_guard lock(gate);
                now=demand;
                demand.list=false;
            }
            if (now.list) {
                vector<Offer> found;
                try {found=readOffers();}
                catch (const winrt::hresult_error& error) {trace(L"widget-offers\t"+std::to_wstring(error.code()));}
                bool changed=false;
                {
                    const std::lock_guard lock(gate);
                    changed=!listed.is_signaled() || !std::equal(offered.begin(),offered.end(),found.begin(),found.end(),
                        [](const Offer& a,const Offer& b) {return a.id==b.id && a.name==b.name;});
                    offered=std::move(found);
                }
                listed.SetEvent();
                if (changed) PostMessageW(watcher,notice,0,0);
            }
            // Whatever Windows answers, the program goes on, without widgets.
            try {
                if (!now.open) host.leave();
                else {
                    host.follow(now.choices);
                    if (album.update(host,now.choices)) {
                        {
                            const std::lock_guard lock(gate);
                            published=album.cards();
                        }
                        PostMessageW(watcher,notice,0,0);
                    }
                }
            } catch (const winrt::hresult_error& error) {
                trace(L"widgets\t"+std::to_wstring(error.code()));
                host.leave();
            } catch (const std::exception&) {host.leave();}
        }
    }
    if (SUCCEEDED(apartment)) RoUninitialize();
}
// Changes what the thread has to do. Starts it the first time.
template<class Change> void ask(Change change) {
    // Windows only gives its widget host to a package.
    static const bool packaged=update::packaged();
    if (!packaged) return;
    if (!worker.joinable()) {
        if (FAILED(stopping.create(wil::EventOptions::ManualReset)) || FAILED(wake.create()) || FAILED(updated.create()) || FAILED(listed.create(wil::EventOptions::ManualReset))) return;
        worker=std::thread(work);
    }
    {
        const std::lock_guard lock(gate);
        change(demand);
    }
    wake.SetEvent();
}
}

void watch(HWND window,UINT message) {
    watcher=window;
    notice=message;
}
void show(const std::set<Choice>& choices) {
    if (!worker.joinable() && choices.empty()) return;
    {
        const std::lock_guard lock(gate);
        if (demand.open && demand.choices==choices) return;
    }
    ask([&](Demand& next) {
        next.open=true;
        next.choices=choices;
    });
}
void rest() {
    if (worker.joinable()) ask([](Demand& next) {next.open=false;});
}
void take() {
    const std::lock_guard lock(gate);
    current=published;
}
// The manifest of a package describes its widgets, each with an icon:
// https://learn.microsoft.com/windows/apps/develop/widgets/widget-provider-manifest
std::optional<Logo> logo(const wstring& id) {
    using namespace winrt::Windows::Data::Xml::Dom;
    // The family of the package comes first in the identifier, and the widget last.
    const auto family=id.substr(0,id.find(L'!')),own=id.substr(id.rfind(L'!')+1);
    UINT32 count=0,length=0;
    if (GetPackagesByPackageFamily(family.c_str(),&count,nullptr,&length,nullptr)!=ERROR_INSUFFICIENT_BUFFER) return {};
    vector<PWSTR> packages(count);
    vector<wchar_t> names(length);
    if (GetPackagesByPackageFamily(family.c_str(),&count,packages.data(),&length,names.data())!=ERROR_SUCCESS) return {};
    for (const auto* package:packages) try {
        UINT32 size=0;
        if (GetPackagePathByFullName(package,&size,nullptr)!=ERROR_INSUFFICIENT_BUFFER) continue;
        vector<wchar_t> folder(size);
        if (GetPackagePathByFullName(package,&size,folder.data())!=ERROR_SUCCESS) continue;
        XmlDocument manifest;
        manifest.LoadXmlFromBuffer(winrt::Windows::Security::Cryptography::CryptographicBuffer::CreateFromByteArray(iconic::readFile(fs::path(folder.data())/L"AppxManifest.xml")));
        for (const auto& widget:manifest.SelectNodes(L"//*[local-name()='Definition']")) {
            if (widget.as<XmlElement>().GetAttribute(L"Id")!=own) continue;
            if (const auto path=widget.SelectSingleNode(L"*[local-name()='ThemeResources']/*[local-name()='Icons']/*[local-name()='Icon']/@Path"))
                return Logo{package,folder.data(),wstring(path.InnerText())};
        }
    }
    catch (const winrt::hresult_error&) {trace(L"widget-manifest\t"+wstring(package));}
    catch (const std::exception&) {trace(L"widget-manifest\t"+wstring(package));}
    return {};
}
std::shared_ptr<const cards::Card> card(const Choice& choice) {
    const auto found=current.find(choice);
    return found==current.end()?nullptr:found->second;
}
bool available() {
    ask([](Demand& next) {next.list=true;});
    if (!worker.joinable()) return false;
    // Without the service, the answer comes at once.
    if (!listed.wait(200)) return true;
    const std::lock_guard lock(gate);
    return !offered.empty();
}
vector<Offer> offers() {
    listed.wait(5000);
    const std::lock_guard lock(gate);
    return offered;
}
vector<int> sizes(const wstring& id) {
    const std::lock_guard lock(gate);
    const auto offer=std::find_if(offered.begin(),offered.end(),[&](const Offer& each) {return each.id==id;});
    return offer==offered.end() || offer->sizes.empty()?vector<int>{0,1,2}:offer->sizes;
}
int nearest(const vector<int>& sizes,int wanted) {
    const auto larger=std::upper_bound(sizes.begin(),sizes.end(),wanted);
    return larger==sizes.begin()?*larger:*std::prev(larger);
}
void stop() {
    if (stopping) stopping.SetEvent();
    if (worker.joinable()) worker.join();
    current.clear();
    published.clear();
}
}
