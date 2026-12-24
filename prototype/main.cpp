#define NOMINMAX
#include <windows.h>
#include <shlwapi.h>
#undef GetCurrentTime
#include <MddBootstrap.h>
#include <WindowsAppSDK-VersionInfo.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <array>
#include <fstream>
#include <optional>
#include "../src/model.h"

namespace {
namespace ui = winrt::Microsoft::UI;
namespace x = ui::Xaml;
namespace c = x::Controls;
namespace fs = std::filesystem;
using PointerArgs=x::Input::PointerRoutedEventArgs;
using std::wstring;
using winrt::box_value;
using winrt::unbox_value;
using winrt::hstring;
constexpr UINT toggle = WM_APP + 10;

x::Media::SolidColorBrush brush(unsigned rgb, int percent=100) {
    return x::Media::SolidColorBrush({static_cast<BYTE>(percent*255/100),static_cast<BYTE>(rgb>>16u),
        static_cast<BYTE>(rgb>>8u),static_cast<BYTE>(rgb)});
}

c::TextBlock text(const wstring& s,double size,unsigned color=0xffffff) {
    c::TextBlock t;
    t.Text(s);
    t.FontSize(size);
    t.Foreground(brush(color));
    t.TextTrimming(x::TextTrimming::CharacterEllipsis);
    t.VerticalAlignment(x::VerticalAlignment::Center);
    return t;
}

tis::Layout sample() {
    tis::Layout data;
    data.initialized=true;
    data.style.labels=tis::Always;
    data.style.wallpaper=false;
    const wchar_t* const groups[]={L"Creation",L"Music",L"Work",L"Development",L"System",L"Leisure"};
    const wchar_t* const names[]={L"Photos",L"Palette",L"Camera",L"Sketch",L"Gallery",
        L"Listen",L"Microphone",L"Headphones",L"Piano",L"Radio",
        L"Mail",L"Calendar",L"Notes",L"Contacts",L"Meeting",
        L"Terminal",L"Code",L"Files",L"Server",L"Browser",
        L"Settings",L"Network",L"Display",L"Calculator",L"Clock",
        L"Games",L"Movies",L"Travel",L"Maps",L"Reading"};
    const unsigned colors[]={0x255c75,0x743f60,0x386352,0x414576,0x735136,0x473d64};
    for (size_t i=0;i<std::size(groups);++i) {
        data.groups.push_back({groups[i],{},i!=0 && i%2==0});
        for (size_t j=0;j<5;++j) {
            const size_t k=i*5+j;
            data.add(i,{std::to_wstring(k),names[k],{}});
            auto& t=data.groups[i].tiles.back();
            if (j==0) {t.color=colors[i]; t.opacity=100;}
            if (k==4) {t.title=L"Mes photos"; t.scale=130; t.y=-6;}
        }
    }
    return data;
}

template<class T>
void fitItem(const T& item) {
    item.Margin({});
    item.Padding({});
    item.MinHeight(0);
    item.HorizontalContentAlignment(x::HorizontalAlignment::Stretch);
    item.VerticalContentAlignment(x::VerticalAlignment::Stretch);
}

void noLocalScroll(const c::ListViewBase& list) {
    list.Padding({});
    list.Margin({});
    list.SelectionMode(c::ListViewSelectionMode::None);
    // Keep sibling motion without delaying the inserted item behind a fade-in.
    x::Media::Animation::TransitionCollection transitions;
    x::Media::Animation::RepositionThemeTransition reposition;
    reposition.IsStaggeringEnabled(false);
    transitions.Append(reposition);
    list.ItemContainerTransitions(transitions);
    c::ScrollViewer::SetVerticalScrollMode(list,c::ScrollMode::Disabled);
    c::ScrollViewer::SetVerticalScrollBarVisibility(list,c::ScrollBarVisibility::Disabled);
    c::ScrollViewer::SetHorizontalScrollMode(list,c::ScrollMode::Disabled);
    c::ScrollViewer::SetHorizontalScrollBarVisibility(list,c::ScrollBarVisibility::Disabled);
}

struct Drag {
    wstring group, tile;
    uint32_t pointer;
    winrt::Windows::Foundation::Point start;
    bool active=false;
    bool isGroup() const {return tile.empty();}
};
class Board {
    fs::path file;
    tis::Layout data;
    std::array<c::ListView,3> columns;
    std::optional<Drag> drag;
    c::TextBlock status;
    c::Border marker,ghost;
    static constexpr int step=128;
    int width() const {return step*data.style.columns;}

    void save() {
        try {
            data.save(file);
            status.Text(L"Layout saved");
        } catch (...) {
            status.Text(L"Saving failed");
        }
    }

    c::GridViewItem makeTile(const wstring& group,const tis::Tile& t) {
        c::GridViewItem item;
        fitItem(item);
        item.Width(step);
        item.Height(step);
        item.Tag(box_value(hstring(t.app.id)));
        x::Automation::AutomationProperties::SetName(item,t.title);
        c::Grid face;
        face.Margin({0,0,4,4});
        face.Background(t.opacity<0 ? brush(data.style.tileColor,data.style.opacity) : brush(t.color,t.opacity));
        auto d=(step-4)*0.53*(t.scale?t.scale:data.style.zoom)/100.;
        c::Canvas canvas;
        x::Media::RectangleGeometry clip;
        clip.Rect({0,0,step-4,step-4});
        canvas.Clip(clip);
        x::FrameworkElement icon{nullptr};
        if (!t.image.empty()) {
            wchar_t url[4096]{};
            DWORD length=static_cast<DWORD>(std::size(url));
            if (SUCCEEDED(UrlCreateFromPathW(t.image.c_str(),url,&length,0))) {
                c::Image img;
                img.Source(x::Media::Imaging::BitmapImage(winrt::Windows::Foundation::Uri(url)));
                icon=img;
            }
        }
        if (!icon) {
            static constexpr wchar_t glyphs[]=L"\ue91b\ue790\ue722\ue70f\ueb9f\ue8d6\ue720\ue7f6\ue8d6\ue93e"
                L"\ue715\ue787\ue70b\ue716\ue714\ue756\ue943\ue8b7\ue968\ue774"
                L"\ue713\ue701\ue7f4\ue8ef\ue823\ue7fc\ue8b2\ue709\ue707\ue736";
            c::FontIcon glyph;
            glyph.FontFamily(x::Media::FontFamily(L"Segoe Fluent Icons"));
            wchar_t sym=glyphs[wcstoul(t.app.id.c_str(),nullptr,10)%(std::size(glyphs)-1)];
            glyph.Glyph(hstring(&sym,1));
            glyph.FontSize(d*0.8);
            glyph.Foreground(brush(0xeff8ff));
            icon=glyph;
        }
        icon.Width(d);
        icon.Height(d);
        c::Canvas::SetLeft(icon,(step-4)*(.5+t.x*.005)-d/2);
        c::Canvas::SetTop(icon,(step-4)*(.5+t.y*.005)-d/2);
        canvas.Children().Append(icon);
        face.Children().Append(canvas);
        if ((t.labels<0?data.style.labels:t.labels)==tis::Always) {
            auto label=text(t.title,12);
            label.Margin({8,0,6,6});
            label.VerticalAlignment(x::VerticalAlignment::Bottom);
            face.Children().Append(label);
        }
        track(face,group,t.app.id,t.title);
        item.Content(face);
        return item;
    }

    static wstring tag(const winrt::Windows::Foundation::IInspectable& item) {
        return unbox_value<hstring>(item.as<x::FrameworkElement>().Tag()).c_str();
    }

    static uint32_t locate(const c::ListViewBase& list,const wstring& id) {
        auto items=list.Items();
        for (uint32_t i=0;i<items.Size();++i) if (tag(items.GetAt(i))==id) return i;
        return items.Size();
    }

    c::GridView gridFor(const wstring& name) const {
        for (const auto& column:columns) {
            auto i=locate(column,name);
            if (i<column.Items().Size()) {
                auto block=column.Items().GetAt(i).as<c::ListViewItem>().Content().as<c::StackPanel>();
                return block.Children().GetAt(1).as<c::GridView>();
            }
        }
        throw std::logic_error("Unknown group");
    }

    void sizeGrid(const c::GridView& grid) const {
        auto n=grid.Items().Size();
        auto cols=static_cast<uint32_t>(data.style.columns);
        const auto rows=(n+cols-1)/cols;
        grid.Height(n?static_cast<double>(step*rows):48.);
    }

    void clearDrag() {
        marker.Visibility(x::Visibility::Collapsed);
        ghost.Visibility(x::Visibility::Collapsed);
        drag.reset();
    }

    void track(const x::UIElement& part,const wstring& group,const wstring& id,const wstring& label) {
        part.PointerPressed([this,group,id,label](const winrt::Windows::Foundation::IInspectable& sender,const PointerArgs& e){
            if (drag || !e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed()) return;
            if (!sender.as<x::UIElement>().CapturePointer(e.Pointer())) return;
            drag=Drag{group,id,e.Pointer().PointerId(),e.GetCurrentPoint(nullptr).Position()};
            ghost.Child(text(label,14));
            e.Handled(true);
        });
        part.PointerMoved([this](auto const&,const PointerArgs& e) {point(e,false);});
        part.PointerReleased([this](auto const&,const PointerArgs& e) {point(e,true);});
        part.PointerCaptureLost([this](auto const&,const PointerArgs& e) {
            if (drag && drag->pointer==e.Pointer().PointerId()) clearDrag();
        });
        part.PointerCanceled([this](auto const&,const PointerArgs& e) {
            if (drag && drag->pointer==e.Pointer().PointerId()) clearDrag();
        });
    }

    void point(const PointerArgs& e,bool drop) {
        if (!drag || drag->pointer!=e.Pointer().PointerId()) return;
        e.Handled(true);
        auto p=e.GetCurrentPoint(nullptr).Position();
        if (!drag->active && (std::abs(p.X-drag->start.X)>=5 || std::abs(p.Y-drag->start.Y)>=5)) {
            drag->active=true;
            ghost.Visibility(x::Visibility::Visible);
        }
        if (drag->active) {
            c::Canvas::SetLeft(ghost,p.X+16);
            c::Canvas::SetTop(ghost,p.Y+14);
            marker.Visibility(x::Visibility::Collapsed);
            for (const auto& col:columns) {
                auto pos=e.GetCurrentPoint(col).Position();
                if (pos.X>=0 && pos.X<width() && pos.Y>=0 && pos.Y<col.ActualHeight()) {
                    route(col,e,drop);
                    break;
                }
            }
        }
        if (drop) clearDrag();
    }

    c::ListViewItem section(const tis::Group& group) {
        c::ListViewItem item;
        fitItem(item);
        item.Width(width());
        item.Tag(box_value(hstring(group.name)));
        c::StackPanel block;
        block.Padding({0,0,0,8});
        c::Grid header;
        header.Background(brush(0,0));
        header.Height(56);
        auto grip=text(L"\ue700",15,0xacc5d4);
        grip.FontFamily(x::Media::FontFamily(L"Segoe Fluent Icons"));
        grip.HorizontalAlignment(x::HorizontalAlignment::Right);
        grip.Margin({0,0,10,0});
        auto title=text(group.name,16);
        title.Margin({0,0,40,0});
        header.Children().Append(title);
        header.Children().Append(grip);
        track(header,group.name,{},group.name);
        block.Children().Append(header);
        c::GridView grid;
        noLocalScroll(grid);
        grid.Width(width());
        for (const auto& t:group.tiles) grid.Items().Append(makeTile(group.name,t));
        sizeGrid(grid);
        block.Children().Append(grid);
        item.Content(block);
        return item;
    }

    void transfer(const wstring& target,uint32_t before) {
        auto source=gridFor(drag->group);
        auto dest=gridFor(target);
        auto old=locate(source,drag->tile);
        if (old>=source.Items().Size()) {clearDrag();return;}
        auto from=static_cast<size_t>(data.index(drag->group));
        auto to=static_cast<size_t>(data.index(target));
        if (from==to && (before==old || before==old+1)) return;
        data.move(from,old,to,before);
        clearDrag();
        source.Items().RemoveAt(old);
        if (from==to && old<before) --before;
        dest.Items().InsertAt(before,makeTile(target,data.groups.at(to).tiles.at(before)));
        sizeGrid(source);
        sizeGrid(dest);
        save();
    }

    void moveGroup(const c::ListView& dest,uint32_t before) {
        for (const auto& source:columns) {
            auto pos=locate(source,drag->group);
            if (pos==source.Items().Size()) continue;
            if (source==dest && pos<before) --before;
            if (source==dest && pos==before) {clearDrag();return;}
            auto part=section(data.groups.at(data.index(drag->group)));
            clearDrag();
            source.Items().RemoveAt(pos);
            dest.Items().InsertAt(before,part);
            // The break belongs to the first group in each column, never to its title.
            std::vector<tis::Group> ordered;
            for (const auto& col:columns) {
                for (uint32_t j=0;j<col.Items().Size();++j) {
                    auto name=tag(col.Items().GetAt(j));
                    auto g=data.groups.at(data.index(name));
                    g.columnBreak=j==0 && !ordered.empty();
                    ordered.push_back(std::move(g));
                }
            }
            data.groups=std::move(ordered);
            save();
            return;
        }
    }

    void indicate(const x::UIElement& part,float left,float top,double w,double h) {
        auto p=part.TransformToVisual(marker.Parent().as<x::UIElement>()).TransformPoint({left,top});
        marker.Width(w);
        marker.Height(h);
        c::Canvas::SetLeft(marker,p.X);
        c::Canvas::SetTop(marker,p.Y);
        marker.Visibility(x::Visibility::Visible);
    }

    void route(const c::ListView& col,const PointerArgs& e,bool drop) {
        if (!drag) return;
        auto items=col.Items();
        uint32_t i=0;
        if (drag->isGroup()) {
            float y=0;
            for (;i<items.Size();++i) {
                auto item=items.GetAt(i).as<c::ListViewItem>();
                if (e.GetCurrentPoint(item).Position().Y<item.ActualHeight()/2) break;
                y+=static_cast<float>(item.ActualHeight());
            }
            if (drop) moveGroup(col,i);
            else indicate(col,0,y,width()-4,3);
        } else {
            for (;i<items.Size();++i) {
                auto item=items.GetAt(i).as<c::ListViewItem>();
                if (e.GetCurrentPoint(item).Position().Y<item.ActualHeight()) break;
            }
            if (i==items.Size()) {marker.Visibility(x::Visibility::Collapsed);return;}
            auto name=tag(items.GetAt(i));
            auto grid=gridFor(name);
            auto pt=e.GetCurrentPoint(grid).Position();
            auto cols=static_cast<uint32_t>(data.style.columns);
            auto row=static_cast<uint32_t>(std::max(0.f,pt.Y)/step);
            auto slot=static_cast<uint32_t>(std::max(0.f,pt.X+step/2.f)/step);
            auto n=grid.Items().Size();
            uint32_t before=pt.Y<0?n:std::min(n,row*cols+slot);
            if (drop) transfer(name,before);
            else {
                bool end=before && before==n && before%cols==0;
                const auto line=(before-(end?1u:0u))/cols;
                const auto left=end?width()-4:static_cast<int>(before%cols)*step;
                indicate(grid,static_cast<float>(left),static_cast<float>(line*step),3,n?step-4:44);
            }
        }
    }

public:
    explicit Board(const fs::path& path) : file(path),data(fs::exists(file)?tis::Layout::load(file):sample()) {}
    bool cancelDrag() {
        if (!drag) return false;
        clearDrag();
        return true;
    }

    c::Grid surface(HWND hwnd) {
        c::Grid root;
        root.RequestedTheme(x::ElementTheme::Dark);
        root.Background(brush(data.style.tint));
        c::ScrollViewer viewer;
        viewer.HorizontalScrollMode(c::ScrollMode::Enabled);
        viewer.HorizontalScrollBarVisibility(c::ScrollBarVisibility::Auto);
        c::StackPanel row;
        row.Orientation(c::Orientation::Horizontal);
        row.Spacing(72);
        row.Margin({86,56,48,54});
        size_t idx=0;
        for (const auto& g:data.groups) {
            if (g.columnBreak && idx+1<columns.size()) ++idx;
            columns[idx].Items().Append(section(g));
        }
        RECT r{};
        GetClientRect(hwnd,&r);
        for (size_t j=0;j<columns.size();++j) {
            auto& col=columns[j];
            noLocalScroll(col);
            col.Width(width());
            col.MinHeight(std::max(64.,r.bottom*96./GetDpiForWindow(hwnd)-110));
            col.VerticalAlignment(x::VerticalAlignment::Top);
            col.Background(brush(0,0));
            row.Children().Append(col);
        }
        viewer.Content(row);
        root.Children().Append(viewer);
        c::Canvas overlay;
        overlay.IsHitTestVisible(false);
        marker.Background(brush(0x71def3));
        marker.Visibility(x::Visibility::Collapsed);
        overlay.Children().Append(marker);
        ghost.Background(brush(0x235773,96));
        ghost.Padding({14,7,14,7});
        ghost.CornerRadius({4,4,4,4});
        ghost.Visibility(x::Visibility::Collapsed);
        overlay.Children().Append(ghost);
        root.Children().Append(overlay);
        c::Button close;
        close.Content(box_value(L"×"));
        close.FontSize(22);
        close.Width(40);
        close.Margin({16,16,0,0});
        close.VerticalAlignment(x::VerticalAlignment::Top);
        close.Click([hwnd](auto const&,auto const&){PostMessageW(hwnd,WM_CLOSE,0,0);});
        root.Children().Append(close);
        status=text(L"Tile in Start    /    WinUI      ·      Drag a tile or the heading of a group",13,0xaac2cf);
        status.Margin({86,22,0,0});
        status.VerticalAlignment(x::VerticalAlignment::Top);
        status.IsHitTestVisible(false);
        root.Children().Append(status);
        return root;
    }
};

LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch (msg) {
    case toggle:
        if (IsWindowVisible(hwnd)) ShowWindow(hwnd,SW_HIDE);
        else {ShowWindow(hwnd,SW_SHOW);SetForegroundWindow(hwnd);}
        return 0;
    case WM_CLOSE: PostQuitMessage(0);return 0;
    default:return DefWindowProcW(hwnd,msg,wp,lp);
    }
}

void run(HINSTANCE instance,const fs::path& file,bool lab) {
    auto controller=ui::Dispatching::DispatcherQueueController::CreateOnCurrentThread();
    {
        auto manager=x::Hosting::WindowsXamlManager::InitializeForCurrentThread();
        WNDCLASSW cls{};
        cls.lpfnWndProc=procedure;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.hInstance=instance;
        cls.lpszClassName=L"TileinStart.WinUI";
        winrt::check_bool(RegisterClassW(&cls));
        RECT r{};
        winrt::check_bool(SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0));
        auto hwnd=CreateWindowExW(WS_EX_TOPMOST,cls.lpszClassName,L"Tile in Start · WinUI",WS_POPUP,
            r.left,r.top,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,nullptr);
        winrt::check_pointer(hwnd);
        x::Hosting::DesktopWindowXamlSource island;
        island.Initialize(ui::GetWindowIdFromWindow(hwnd));
        auto bridge=island.SiteBridge();
        bridge.MoveAndResize({0,0,r.right-r.left,r.bottom-r.top});
        Board board(file);
        island.Content(board.surface(hwnd));
        bridge.Show();
        ShowWindow(hwnd,SW_SHOW);
        SetForegroundWindow(hwnd);
        MSG msg{};
        while (GetMessageW(&msg,nullptr,0,0)>0) {
            if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
                if (board.cancelDrag()) continue;
                if (!lab) break;
                ShowWindow(hwnd,SW_HIDE);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        island.Content(nullptr);
        island.Close();
        DestroyWindow(hwnd);
        manager.Close();
    }
    controller.ShutdownQueue();
}

struct Runtime {
    Runtime() {
        PACKAGE_VERSION version{};
        version.Version=WINDOWSAPPSDK_RUNTIME_VERSION_UINT64;
        winrt::check_hresult(MddBootstrapInitialize(WINDOWSAPPSDK_RELEASE_MAJORMINOR,nullptr,version));
    }
    ~Runtime() {MddBootstrapShutdown();}
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const wstring options(args);
    const bool lab=options.rfind(L"--lab=",0)==0;
    fs::path dir=tis::expanded(L"%LOCALAPPDATA%") + L"\\TileinStart-WinUI";
    if (lab) {
        auto id=options.substr(6);
        id.erase(id.find_last_not_of(L" \t")+1);
        if (id.size()!=32 || id.find_first_not_of(L"0123456789abcdef")!=wstring::npos) return 8;
        dir/=L"Lab-"+id;
    }
    try {
        fs::create_directories(dir);
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        Runtime runtime;
        run(instance,dir/L"layout.json",lab);
        return 0;
    } catch (...) {
        auto err=winrt::to_hresult();
        auto message=winrt::to_message();
        if (lab) std::ofstream(dir/L"error.log")<<std::hex<<static_cast<unsigned long>(err)<<" "<<winrt::to_string(message);
        else MessageBoxW(nullptr,message.c_str(),L"Tile in Start · WinUI (Windows App Runtime 2.5.1+)",MB_ICONERROR);
        return 1;
    }
}
