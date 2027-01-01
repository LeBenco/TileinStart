#include "svg.h"
#include <d2d1_3.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace tis {
namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT side=256; // Enough for an icon on a tile of three places.

// Makes the picture as large as the square. Its own size would leave it in a corner.
void fill(ID2D1SvgDocument& document) {
    ComPtr<ID2D1SvgElement> root;
    document.GetRoot(&root);
    if (!root) return;
    if (!root->IsAttributeSpecified(L"viewBox")) {
        D2D1_SVG_LENGTH width{},height{};
        if (FAILED(root->GetAttributeValue(L"width",&width)) || FAILED(root->GetAttributeValue(L"height",&height)) ||
            width.units!=D2D1_SVG_LENGTH_UNITS_NUMBER || height.units!=D2D1_SVG_LENGTH_UNITS_NUMBER || width.value<=0 || height.value<=0) return;
        const D2D1_SVG_VIEWBOX whole{0,0,width.value,height.value};
        if (FAILED(root->SetAttributeValue(L"viewBox",D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX,&whole,sizeof(whole)))) return;
    }
    for (const auto* name:{L"width",L"height"}) if (root->IsAttributeSpecified(name)) root->RemoveAttribute(name);
}
}
Picture drawing(const std::string& file) {
    if (file.find("<svg")==std::string::npos) return {};
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(file.data()),static_cast<UINT>(file.size())));
    ComPtr<IWICImagingFactory> images;
    ComPtr<IWICBitmap> sheet;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1DeviceContext5> context; // Since version 1703 of Windows 10.
    ComPtr<ID2D1SvgDocument> document;
    const auto format=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    if (!stream || FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&images))) ||
        FAILED(images->CreateBitmap(side,side,GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&sheet)) ||
        FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf())) ||
        FAILED(factory->CreateWicBitmapRenderTarget(sheet.Get(),format,&target)) || FAILED(target.As(&context)) ||
        FAILED(context->CreateSvgDocument(stream.Get(),{side,side},&document))) return {};
    fill(*document.Get());
    context->BeginDraw();
    context->Clear();
    context->DrawSvgDocument(document.Get());
    if (FAILED(context->EndDraw())) return {};
    auto picture=std::make_shared<Gdiplus::Bitmap>(static_cast<INT>(side),static_cast<INT>(side),PixelFormat32bppPARGB);
    const Gdiplus::Rect all(0,0,side,side);
    Gdiplus::BitmapData pixels{};
    if (picture->LockBits(&all,Gdiplus::ImageLockModeWrite,PixelFormat32bppPARGB,&pixels)!=Gdiplus::Ok) return {};
    const auto copied=sheet->CopyPixels(nullptr,static_cast<UINT>(pixels.Stride),static_cast<UINT>(pixels.Stride)*side,static_cast<BYTE*>(pixels.Scan0));
    picture->UnlockBits(&pixels);
    return SUCCEEDED(copied)?picture:Picture{};
}
}
