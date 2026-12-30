// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "window.h"

#include <d3d11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <algorithm>
#include <chrono>
#include <thread>

namespace cxxime::chat {
namespace {

namespace capture = winrt::Windows::Graphics::Capture;
namespace dx = winrt::Windows::Graphics::DirectX;
using Access = Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;

struct Shot {
    capture::Direct3D11CaptureFramePool pool{nullptr};
    capture::GraphicsCaptureSession session{nullptr};
    capture::Direct3D11CaptureFrame frame{nullptr};
    ~Shot() {
        try {
            if (frame) frame.Close();
            if (session) session.Close();
            if (pool) pool.Close();
        } catch (const winrt::hresult_error&) {
            // A lost graphics device can close the pool before us.
        }
    }
};

// Target one HWND, never a monitor or a desktop DC. Overlapping windows (including the
// candidate bar) are not part of the frame. Leave Windows' capture indicator alone.
winrt::com_ptr<ID3D11Texture2D> take_picture(const Target& target, const Config::ChatArea& area,
                                             ID3D11Device* device, ID3D11DeviceContext* context,
                                             bool (*cancelled)(void*), void* job) {
    RECT bounds{};
    if (!window_bounds(target.window, bounds) || !target.current() || cancelled(job)) return {};
    auto interop =
        winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    capture::GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(interop->CreateForWindow(
        target.window, winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));
    const auto size = item.Size();
    if (size.Width <= 0 || size.Width > 8192 || size.Height <= 0 || size.Height > 8192) return {};
    const auto& r = area.rect;
    const D3D11_BOX crop{
        UINT(MulDiv(size.Width, r[0], 10000)), UINT(MulDiv(size.Height, r[1], 10000)), 0,
        UINT(MulDiv(size.Width, r[2], 10000)), UINT(MulDiv(size.Height, r[3], 10000)), 1};
    if (crop.right > UINT(size.Width) || crop.bottom > UINT(size.Height) ||
        crop.right <= crop.left || crop.bottom <= crop.top || crop.right - crop.left > 4096 ||
        crop.bottom - crop.top > 4096)
        return {};

    winrt::com_ptr<IDXGIDevice> dxgi;
    winrt::check_hresult(device->QueryInterface(IID_PPV_ARGS(dxgi.put())));
    winrt::com_ptr<IInspectable> wrapper;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), wrapper.put()));
    Shot shot;
    shot.pool = capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
        wrapper.as<dx::Direct3D11::IDirect3DDevice>(),
        dx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 1, size);
    shot.session = shot.pool.CreateCaptureSession(item);
    if (auto options = shot.session.try_as<capture::IGraphicsCaptureSession2>())
        options.IsCursorCaptureEnabled(false);
    if (cancelled(job) || !target.current()) return {};
    shot.session.StartCapture();
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(180);
    while (!(shot.frame = shot.pool.TryGetNextFrame())) {
        if (std::chrono::steady_clock::now() >= until || cancelled(job)) return {};
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    RECT now{};
    const auto content = shot.frame.ContentSize();
    if (content.Width != size.Width || content.Height != size.Height ||
        !window_bounds(target.window, now) || !EqualRect(&bounds, &now) || !target.current() ||
        cancelled(job))
        return {};

    winrt::com_ptr<ID3D11Texture2D> source;
    winrt::check_hresult(
        shot.frame.Surface().as<Access>()->GetInterface(IID_PPV_ARGS(source.put())));
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    if (desc.Width < crop.right || desc.Height < crop.bottom ||
        desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
        return {};
    desc.Width = crop.right - crop.left;
    desc.Height = crop.bottom - crop.top;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.BindFlags = desc.MiscFlags = 0;
    winrt::com_ptr<ID3D11Texture2D> region;
    winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, region.put()));
    context->CopySubresourceRegion(region.get(), 0, 0, 0, 0, source.get(), 0, &crop);
    return region; // the full frame and the capture session close here, before OCR
}

} // namespace

struct Capture::Device {
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> context;

    Device() {
        winrt::check_hresult(D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
            0, D3D11_SDK_VERSION, d3d.put(), nullptr, context.put()));
    }
};

Capture::Capture() = default;
Capture::~Capture() = default;

std::string Capture::read(Reader& reader, const Target& target, const Config::ChatArea& area,
                          bool (*cancelled)(void*), void* job) {
    try {
        if (!capture::GraphicsCaptureSession::IsSupported() || cancelled(job) || !target.current())
            return {};
        if (!device_) device_ = std::make_unique<Device>();
        auto* context = device_->context.get();
        auto crop = take_picture(target, area, device_->d3d.get(), context, cancelled, job);
        if (!crop || cancelled(job)) return {};
        D3D11_TEXTURE2D_DESC desc{};
        crop->GetDesc(&desc);
        D3D11_MAPPED_SUBRESOURCE map{};
        winrt::check_hresult(context->Map(crop.get(), 0, D3D11_MAP_READ, 0, &map));
        const Pixels pixels{static_cast<const std::uint8_t*>(map.pData), int(desc.Width),
                            int(desc.Height), int(map.RowPitch)};
        char text[kTextBytes]{};
        const bool ok = reader.recognize(pixels, text, sizeof(text), cancelled, job);
        context->Unmap(crop.get(), 0);
        std::string result;
        if (ok && target.current() && !cancelled(job)) result = text;
        SecureZeroMemory(text, sizeof(text));
        return result;
    } catch (...) {
        // Protected windows, unsupported Windows versions and lost devices all leave typing alone.
        device_.reset();
        return {};
    }
}

} // namespace cxxime::chat
