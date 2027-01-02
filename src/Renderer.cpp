#include "Renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <regex>

#include "BannerLayout.h"
#include "Folds.h"
#include "PaneGrid.h"
#include "PluginIcons.h"
#include "Theme.h"
#include "Timezone.h"
#include "Utf.h"

namespace tn {

namespace {

uint32_t Xterm256ToRgb(int idx, const ColorScheme& scheme) {
    if (idx < 0) return scheme.foreground;
    if (idx < 16) return scheme.palette[idx];
    if (idx < 232) {
        int n = idx - 16;
        int r = (n / 36) % 6, g = (n / 6) % 6, b = n % 6;
        auto comp = [](int v) -> uint32_t { return v == 0 ? 0u : static_cast<uint32_t>(55 + v * 40); };
        return (comp(r) << 16) | (comp(g) << 8) | comp(b);
    }
    uint32_t gray = static_cast<uint32_t>(8 + (idx - 232) * 10);
    return (gray << 16) | (gray << 8) | gray;
}

constexpr uint32_t kElevatedColor = 0xC2410C;    // sessions running as administrator
constexpr uint32_t kProductionBgActive = 0x991B1B;
constexpr uint32_t kProductionBgInactive = 0x6B1414;
constexpr uint32_t kProductionBadge = 0xDC2626;
constexpr uint32_t kProductionAccent = 0xFACC15;  // high-contrast amber warning outline
constexpr uint32_t kProductionBorder = 0xEF4444;

uint32_t KindBadgeColor(const std::string& kind) {
    if (kind == "wsl") return 0xE95420;
    if (kind == "ssh") return 0xC0392B;
    if (kind == "telnet") return 0x0E7490;
    if (kind == "serial") return 0x8E44AD;
    if (kind == "remote") return 0x16A085;
    if (kind == "rcon") return 0x10B981;
    if (kind == "web") return 0x18BCF2;
    return 0x2D7DD2;
}

std::string Upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// Mask IPv4 addresses and secret assignments when Privacy / Screen-Share Mode is active.
std::u32string MaskSensitiveLine(const std::u32string& in) {
    std::string utf8 = WideToUtf8(U32ToWide(in));
    static const std::regex kIpRe(R"(\b\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b)");
    static const std::regex kSecretRe(R"(((TOKEN|SECRET|PASSWORD|API_KEY|PASS)\s*[=:]\s*)(\S+))", std::regex::icase);
    try {
        std::string masked = std::regex_replace(utf8, kIpRe, "***.***.***.***");
        masked = std::regex_replace(masked, kSecretRe, "$1********");
        return DecodeUtf8(masked);
    } catch (const std::regex_error&) {
        return std::u32string(in.size(), U'*');  // can't be searched: hidden as a whole
    }
}

}  // namespace

bool Renderer::Initialize(HWND hwnd) {
    hwnd_ = hwnd;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwFactory_.GetAddressOf()))))
        return false;
    UINT dpi = GetDpiForWindow(hwnd);
    dpiX_ = dpiY_ = dpi > 0 ? static_cast<float>(dpi) : 96.0f;
    UpdateTextFormat();
    return EnsureDeviceResources();
}

void Renderer::SetFont(const std::string& fontFace, float fontSizeDip) {
    std::wstring wf = Utf8ToWide(fontFace.empty() ? "Cascadia Mono" : fontFace);
    float sz = std::clamp(fontSizeDip, 6.0f, 72.0f);
    if (wf == fontFace_ && std::fabs(sz - fontSizeDip_) < 0.05f && termFormat_) return;
    fontFace_ = wf;
    fontSizeDip_ = sz;
    UpdateTextFormat();
}

void Renderer::SetPaneFont(const Settings& cfg, const Profile& prof, double zoomDelta) {
    const PaneFont font = FontForPane(cfg, prof, zoomDelta);
    SetFont(font.face, font.size);
}

void Renderer::UpdateTextFormat() {
    if (!dwFactory_) return;
    termFormat_.Reset();
    termBoldFormat_.Reset();
    uiFormat_.Reset();
    uiSmallFormat_.Reset();

    auto makeTermFmt = [&](DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out) {
        HRESULT hr = dwFactory_->CreateTextFormat(fontFace_.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, fontSizeDip_, L"en-us",
                                                  out.GetAddressOf());
        if (FAILED(hr)) {
            dwFactory_->CreateTextFormat(L"Consolas", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, fontSizeDip_, L"en-us", out.GetAddressOf());
        }
        if (out) out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };

    makeTermFmt(DWRITE_FONT_WEIGHT_NORMAL, termFormat_);
    makeTermFmt(DWRITE_FONT_WEIGHT_BOLD, termBoldFormat_);

    dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-us", uiFormat_.GetAddressOf());
    dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"en-us", uiSmallFormat_.GetAddressOf());
    if (uiFormat_) uiFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (uiSmallFormat_) uiSmallFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    // The host's clock: twice the UI's text, centred in its box.
    clockFormat_.Reset();
    dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 25.0f, L"en-us", clockFormat_.GetAddressOf());
    if (clockFormat_) {
        clockFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        clockFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        clockFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    iconFormat_.Reset();
    trimmedFormat_.Reset();
    rightFormat_.Reset();
    dwFactory_->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", iconFormat_.GetAddressOf());
    auto makeListFormat = [&](ComPtr<IDWriteTextFormat>& format) {
        dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", format.GetAddressOf());
        if (format) format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    makeListFormat(trimmedFormat_);
    makeListFormat(rightFormat_);
    if (iconFormat_) {
        iconFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        iconFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (trimmedFormat_) {
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwFactory_->CreateEllipsisTrimmingSign(trimmedFormat_.Get(), ellipsis.GetAddressOf())))
            trimmedFormat_->SetTrimming(&trimming, ellipsis.Get());
        trimmedFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (rightFormat_) {
        rightFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        rightFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Measure the monospace cell using an 'M' glyph layout.
    auto measure = [&](IDWriteTextFormat* fmt, DWRITE_TEXT_METRICS& m) {
        ComPtr<IDWriteTextLayout> layout;
        return fmt && SUCCEEDED(dwFactory_->CreateTextLayout(L"M", 1, fmt, 1000.0f, 1000.0f, layout.GetAddressOf())) &&
               SUCCEEDED(layout->GetMetrics(&m));
    };
    termSpacing_ = termBoldSpacing_ = 0.0f;
    DWRITE_TEXT_METRICS m{};
    if (measure(termFormat_.Get(), m)) {
        // Snap the cell to whole device pixels so adjacent cell backgrounds meet without seams. Text is then spaced
        // to match when drawn; otherwise it drifts away from the cursor and highlights along the line.
        float scale = dpiScale();
        cellWidth_ = std::max(4.0f, std::round(m.widthIncludingTrailingWhitespace * scale) / scale);
        cellHeight_ = std::max(8.0f, std::ceil(m.height * 1.1f));
        termSpacing_ = termBoldSpacing_ = cellWidth_ - m.widthIncludingTrailingWhitespace;
        DWRITE_TEXT_METRICS bold{};
        if (measure(termBoldFormat_.Get(), bold)) termBoldSpacing_ = cellWidth_ - bold.widthIncludingTrailingWhitespace;
    }
}

bool Renderer::EnsureDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left)),
                                   static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top)));
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = dpiX_;
    props.dpiY = dpiY_;
    // Don't wait for vertical sync: the panel's two windows repaint together while sliding, and each would wait.
    if (FAILED(d2dFactory_->CreateHwndRenderTarget(
            props, D2D1::HwndRenderTargetProperties(hwnd_, size, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
            rt_.GetAddressOf())))
        return false;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (FAILED(rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush_.GetAddressOf()))) {
        DiscardDeviceResources();
        return false;
    }
    return true;
}

void Renderer::DiscardDeviceResources() {
    imageCache_.clear();  // bitmaps belong to the render target
    backgroundCache_.clear();
    iconBitmapCache_.clear();
    fileIconCache_.clear();
    brush_.Reset();
    rt_.Reset();
}

// The image as a bitmap for this render target, made once: from its pixels, or decoded from its file by WIC.
ID2D1Bitmap* Renderer::ImageBitmap(const InlineImage& image) {
    CachedImage& c = imageCache_[image.id];
    c.lastFrame = frame_;
    if (c.bitmap || c.failed) return c.bitmap.Get();
    c.failed = true;  // until it works
    const D2D1_BITMAP_PROPERTIES props =
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (!image.pixels.empty()) {
        // 0xAARRGGBB in memory is B, G, R, A: premultiplied as Direct2D wants it.
        std::vector<uint32_t> premultiplied(image.pixels.size());
        for (size_t i = 0; i < image.pixels.size(); ++i) {
            const uint32_t v = image.pixels[i], a = v >> 24;
            if (a == 255 || a == 0) {
                premultiplied[i] = a ? v : 0;
            } else {
                auto ch = [&](int shift) { return (((v >> shift) & 0xFF) * a / 255) << shift; };
                premultiplied[i] = (a << 24) | ch(16) | ch(8) | ch(0);
            }
        }
        if (FAILED(rt_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(image.pixelWidth), static_cast<UINT32>(image.pixelHeight)),
                                     premultiplied.data(), static_cast<UINT32>(image.pixelWidth) * 4, props,
                                     c.bitmap.GetAddressOf())))
            return nullptr;
    } else {
        if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_PPV_ARGS(wic_.GetAddressOf()))))
            return nullptr;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(wic_->CreateStream(stream.GetAddressOf())) ||
            FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(image.file.data())),
                                                static_cast<DWORD>(image.file.size()))) ||
            FAILED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) ||
            FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || FAILED(wic_->CreateFormatConverter(converter.GetAddressOf())) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom)) ||
            FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, c.bitmap.GetAddressOf())))
            return nullptr;
    }
    c.failed = false;
    return c.bitmap.Get();
}

ID2D1Bitmap* Renderer::BackgroundBitmap(const std::string& path) {
    CachedImage& c = backgroundCache_[path];
    if (c.bitmap || c.failed) return c.bitmap.Get();
    c.failed = true;  // until it works
    if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(wic_.GetAddressOf()))))
        return nullptr;
    wchar_t expanded[MAX_PATH * 2] = {};
    const std::wstring wide = Utf8ToWide(path);
    if (!ExpandEnvironmentStringsW(wide.c_str(), expanded, static_cast<DWORD>(std::size(expanded)))) return nullptr;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateDecoderFromFilename(expanded, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                               decoder.GetAddressOf())) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || FAILED(wic_->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)) ||
        FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, c.bitmap.GetAddressOf())))
        return nullptr;
    c.failed = false;
    return c.bitmap.Get();
}

ID2D1Bitmap* Renderer::FileIconBitmap(const std::string& path) {
    if (path.empty() || !rt_) return nullptr;
    const std::wstring wide = Utf8ToWide(path);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &info)) return nullptr;
    const uint64_t written = (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) |
                             info.ftLastWriteTime.dwLowDateTime;
    FileIcon& c = fileIconCache_[path];
    if (c.written == written && (c.bitmap || c.failed)) return c.bitmap.Get();
    c = FileIcon{};
    c.written = written;
    c.failed = true;  // until it works
    if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(wic_.GetAddressOf()))))
        return nullptr;
    // Scaled once to 32 x 32 with a good filter (a favicon can be 16 or 512 pixels), then drawn at 16 DIPs.
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(wic_->CreateDecoderFromFilename(wide.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                               decoder.GetAddressOf())) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || FAILED(frame->GetSize(&w, &h)) || !w || !h ||
        w > 4096 || h > 4096 || FAILED(wic_->CreateBitmapScaler(scaler.GetAddressOf())) ||
        FAILED(scaler->Initialize(frame.Get(), 32, 32, WICBitmapInterpolationModeFant)) ||
        FAILED(wic_->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)) ||
        FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, c.bitmap.GetAddressOf())))
        return nullptr;
    c.failed = false;
    return c.bitmap.Get();
}

ID2D1Bitmap* Renderer::ResourceIconBitmap(unsigned resId) {
    if (resId == 0 || !rt_) return nullptr;
    CachedImage& c = iconBitmapCache_[resId];
    if (c.bitmap || c.failed) return c.bitmap.Get();
    c.failed = true;  // until it works
    if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(wic_.GetAddressOf()))))
        return nullptr;
    HICON hIcon = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resId), IMAGE_ICON, 32,
                                                     32, LR_DEFAULTCOLOR));
    if (!hIcon) return nullptr;
    ComPtr<IWICBitmap> wicBmp;
    ComPtr<IWICFormatConverter> converter;
    const bool ok =
        SUCCEEDED(wic_->CreateBitmapFromHICON(hIcon, wicBmp.GetAddressOf())) &&
        SUCCEEDED(wic_->CreateFormatConverter(converter.GetAddressOf())) &&
        SUCCEEDED(converter->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                        0.0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, c.bitmap.GetAddressOf()));
    DestroyIcon(hIcon);
    if (!ok) return nullptr;
    c.failed = false;
    return c.bitmap.Get();
}

void Renderer::DrawImages(const Terminal& term, const std::vector<ViewRow>& view, const RectF& content, bool privacy) {
    if (view.empty()) return;
    for (const ImagePlacement& p : term.images()) {
        if (p.alt != term.altScreen()) continue;
        // Its row in the view; one that starts above it is placed as if the lines between weren't folded, and one in
        // folded output isn't shown.
        int64_t row = p.line - view.front().line;
        if (p.line >= view.front().line) {
            row = -1;
            for (size_t r = 0; r < view.size(); ++r)
                if (view[r].hidden == 0 && view[r].line == p.line) row = static_cast<int64_t>(r);
            if (row < 0) continue;
        }
        if (row + p.rows <= 0 || row >= term.rows()) continue;
        const float left = content.left + static_cast<float>(p.col) * cellWidth_;
        const float top = content.top + static_cast<float>(row) * cellHeight_;
        const D2D1_RECT_F where = D2D1::RectF(left, top, left + p.width, top + p.height);
        if (privacy) {
            // It could show anything: only where it is.
            brush_->SetColor(RgbToD2D(0x3A4252));
            rt_->FillRectangle(where, brush_.Get());
            continue;
        }
        if (ID2D1Bitmap* bitmap = ImageBitmap(*p.image))
            rt_->DrawBitmap(bitmap, where, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
}

bool Renderer::SetDpi(float dpi) {
    if (dpi <= 0.0f || dpi == dpiX_) return false;
    dpiX_ = dpiY_ = dpi;
    UpdateTextFormat();  // The cell width is snapped to device pixels, so it depends on the DPI.
    if (rt_) rt_->SetDpi(dpiX_, dpiY_);
    return true;
}

void Renderer::Resize(UINT width, UINT height) {
    if (rt_) {
        rt_->Resize(D2D1::SizeU(std::max(1u, width), std::max(1u, height)));
    }
}

D2D1_COLOR_F Renderer::RgbToD2D(uint32_t rgb, float alpha) {
    float r = static_cast<float>((rgb >> 16) & 0xFF) / 255.0f;
    float g = static_cast<float>((rgb >> 8) & 0xFF) / 255.0f;
    float b = static_cast<float>(rgb & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

D2D1_COLOR_F Renderer::ResolveColor(Color c, const ColorScheme& scheme, bool isForeground, uint16_t attrs) const {
    uint32_t rgb = isForeground ? scheme.foreground : scheme.background;
    int kind = ColorKind(c);
    if (kind == 1) {
        int idx = static_cast<int>(c & 0xFF);
        if (isForeground && (attrs & kBold) && idx < 8) idx += 8;
        rgb = Xterm256ToRgb(idx, scheme);
    } else if (kind == 2) {
        rgb = c & 0xFFFFFF;
    }
    float alpha = (isForeground && (attrs & kFaint)) ? 0.6f : 1.0f;
    return RgbToD2D(rgb, alpha);
}

RectF Renderer::PaneContentRect(const RectF& paneBounds, float padding) const {
    return GridContentRect(paneBounds, padding, kPaneHeaderHeight, cellWidth_, cellHeight_);
}

void Renderer::Render(RenderState& state) {
    if (!EnsureDeviceResources() || !state.settings || !state.tabs) return;
    // Bitmaps of images no longer drawn are let go after a while.
    if (++frame_ % 300 == 0)
        for (auto it = imageCache_.begin(); it != imageCache_.end();)
            it = frame_ - it->second.lastFrame > 600 ? imageCache_.erase(it) : std::next(it);

    D2D1_SIZE_F sz = rt_->GetSize();
    float width = sz.width;
    float height = sz.height;

    const Settings& cfg = *state.settings;
    const UiPalette ui = UiPaletteFor(cfg.theme);

    rt_->BeginDraw();
    rt_->Clear(RgbToD2D(ui.chromeBg));

    rt_->SetTransform(D2D1::Matrix3x2F::Translation(0.0f, -state.paneShift));

    RectF workArea{0.0f, 0.0f, width - state.reservedRight, height};
    haveCursorLine_ = false;
    hostClocks_.clear();
    state.paneLayouts.clear();
    state.dividerHits.clear();

    if (state.activeTab < state.tabs->size()) {
        Tab* tab = (*state.tabs)[state.activeTab].get();
        ComputePaneLayout(tab->root.get(), tab->zoomedPane, workArea, kPaneGap, state.paneLayouts, state.dividerHits);

        for (const auto& pl : state.paneLayouts) {
            bool isActive = (pl.pane == tab->activePane);
            bool isZoomed = (tab->zoomedPane == pl.pane);
            DrawPane(state, pl.pane, pl.bounds, isActive, isZoomed, tab->broadcastInput);
        }

        // Draw split dividers.
        brush_->SetColor(RgbToD2D(ui.divider));
        for (const auto& div : state.dividerHits) {
            rt_->FillRectangle(D2D1::RectF(div.barRect.left, div.barRect.top, div.barRect.right, div.barRect.bottom),
                               brush_.Get());
        }
    }


    // Section menus belong to the tab bar's window.
    if (state.overlay != OverlayMode::None && state.overlay != OverlayMode::SectionMenu) {
        DrawOverlay(state, width, height);
    }

    focusBannerRect_ = RectF{};
    if (state.focusMode) DrawFocusBanner(state, RectF{0.0f, 0.0f, width - state.reservedRight, height});
    if (!state.statusBanner.empty()) DrawStatusBanner(state, RectF{0.0f, 0.0f, width - state.reservedRight, height});
    else bannerRect_ = bannerHelpRect_ = RectF{};
    if (state.overlay == OverlayMode::None) DrawLinkHint(state, RectF{0.0f, 0.0f, width - state.reservedRight, height});

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
        InvalidateRect(hwnd_, nullptr, FALSE);  // nothing was shown: drawn again, with a new one
    }
}

float Renderer::MeasureText(const std::wstring& text, IDWriteTextFormat* format) const {
    ComPtr<IDWriteTextLayout> layout;
    DWRITE_TEXT_METRICS m{};
    if (FAILED(dwFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, 100000.0f, 1000.0f,
                                            layout.GetAddressOf())) ||
        FAILED(layout->GetMetrics(&m)))
        return 0.0f;
    return std::ceil(m.widthIncludingTrailingWhitespace);
}

// Measures the tab bar and any open section menu, filling in the state's bar and hit-test rectangles.
void Renderer::LayoutBar(RenderState& state, float minWidth, float maxWidth, float maxHeight) {
    state.barItems.clear();
    state.sectionHits.clear();
    state.menuHits.clear();
    state.menuRect = state.menuMore[0] = state.menuMore[1] = RectF{};
    state.scrollLeft = state.scrollRight = RenderState::BarArrow{};
    if (!uiFormat_ || !uiSmallFormat_ || !state.tabs || !state.settings) return;

    const auto& tabs = *state.tabs;
    const size_t count = state.sections.size();
    state.barItems.resize(count);
    std::vector<std::wstring> shortBadges(count);
    std::vector<float> labelW(count), longW(count), shortW(count);
    auto badgeWidth = [](float textW) { return textW > 0.0f ? std::max(18.0f, textW) + 11.0f : 2.0f; };
    const float kGap = 4.0f, kMargin = 8.0f, kPadding = 26.0f;  // kPadding fits the activity dot.
    float longTotal = 2.0f * kMargin - kGap, shortTotal = longTotal;

    // Too many sections for the F keys: show some of them, between arrows on F1 and F12.
    const bool scrolls = BarScrolls(count);
    const BarView view = BarShown(state.sectionScroll, count);
    state.sectionScroll = view.first;
    const size_t firstShown = view.first, lastShown = view.last;
    const bool fkeys = state.settings->tabSwitchFKeys;
    auto keyOf = [&](size_t i) -> int {  // 0 for F1, or -1 for none
        if (!fkeys || i < firstShown || i >= lastShown) return -1;
        if (scrolls) return static_cast<int>(i - firstShown + (view.left ? 1 : 0));
        return i < kBarFKeys && !state.sections[i].hidden ? static_cast<int>(i) : -1;
    };
    std::wstring arrowShort[2];
    float arrowLongW[2] = {}, arrowShortW[2] = {}, arrowGlyphW = 0.0f;
    if (scrolls) {
        arrowGlyphW = MeasureText(L"\x25B6", uiFormat_.Get());
        RenderState::BarArrow* arrows[2] = {&state.scrollLeft, &state.scrollRight};
        for (int a = 0; a < 2; ++a) {
            const unsigned vk = a == 0 ? VK_F1 : VK_F12;
            float longText = 0.0f, shortText = 0.0f;
            arrows[a]->badge.clear();
            arrowShort[a].clear();
            if (fkeys && (a == 0 ? view.left : view.right)) {  // At its end, an arrow's key goes to a section.
                arrows[a]->badge = Utf8ToWide(KeyChordToString(KeyChord{state.settings->tabSwitchMods, vk}));
                arrowShort[a] = Utf8ToWide(KeyChordToString(KeyChord{0, vk}));
                longText = MeasureText(arrows[a]->badge, uiSmallFormat_.Get());
                shortText = MeasureText(arrowShort[a], uiSmallFormat_.Get());
            }
            arrowLongW[a] = badgeWidth(longText);
            arrowShortW[a] = badgeWidth(shortText);
            longTotal += arrowLongW[a] + arrowGlyphW + kPadding + kGap;
            shortTotal += arrowShortW[a] + arrowGlyphW + kPadding + kGap;
        }
        state.scrollLeft.enabled = view.left;
        state.scrollRight.enabled = view.right;
    }

    for (size_t i = 0; i < count; ++i) {
        BarItem& it = state.barItems[i];
        size_t open = 0;
        for (size_t ti = 0; ti < tabs.size(); ++ti) {
            const Tab& t = *tabs[ti];
            if (t.section != state.sections[i].name) continue;
            ++open;
            // Progress shows for every session, the one in use too.
            int ps = 0, pv = 0;
            if (t.Progress(ps, pv) && (ProgressRank(ps) > ProgressRank(it.progressState) ||
                                       (ps == it.progressState && pv > it.progressValue))) {
                it.progressState = ps;
                it.progressValue = pv;
            }
            if (ti == state.activeTab) {
                it.active = true;
                continue;
            }
            it.bell = it.bell || t.HasBell();
            it.activity = it.activity || t.HasUnreadActivity();
        }
        it.open = open > 0;
        it.color = state.sections[i].color;
        const std::string secIcon = SectionIcon(state.settings->ActiveIcons(), state.sections[i].name);
        it.iconResId = secIcon.empty() ? SectionIconResourceId(state.sections[i].name) : 0;
        it.label = Utf8ToWide((secIcon.empty() ? std::string() : secIcon + " ") + state.sections[i].name);
        if (open > 0) it.label += L" (" + std::to_wstring(open) + L")";
        if (i < firstShown || i >= lastShown) {
            // Scrolled out of view: its arrow shows a dot for it.
            RenderState::BarArrow& arrow = i < firstShown ? state.scrollLeft : state.scrollRight;
            arrow.bell = arrow.bell || it.bell;
            arrow.activity = arrow.activity || it.activity;
            continue;
        }
        constexpr float kBarIconSpan = 21.0f;  // 16 DIP icon + 5 DIP gap
        labelW[i] = MeasureText(it.label, uiFormat_.Get()) + (it.iconResId != 0 ? kBarIconSpan : 0.0f);
        float longText = 0.0f, shortText = 0.0f;
        if (const int key = keyOf(i); key >= 0) {
            const unsigned vk = VK_F1 + static_cast<unsigned>(key);
            it.badge = Utf8ToWide(KeyChordToString(KeyChord{state.settings->tabSwitchMods, vk}));
            shortBadges[i] = Utf8ToWide(KeyChordToString(KeyChord{0, vk}));
            longText = MeasureText(it.badge, uiSmallFormat_.Get());
            shortText = MeasureText(shortBadges[i], uiSmallFormat_.Get());
        }
        longW[i] = badgeWidth(longText);
        shortW[i] = badgeWidth(shortText);
        longTotal += longW[i] + labelW[i] + kPadding + kGap;
        shortTotal += shortW[i] + labelW[i] + kPadding + kGap;
    }

    // Plugins' marks come after the tabs.
    std::vector<float> markW;
    for (const auto& mark : state.barMarks) {
        markW.push_back(MeasureText(mark.label, uiSmallFormat_.Get()) + 28.0f);
        longTotal += markW.back() + kGap;
        shortTotal += markW.back() + kGap;
    }
    // Then the switches: a track and a label, short ("Pin") when the full ones don't fit.
    constexpr float kTrack = 26.0f, kSwitchPad = 14.0f;
    std::vector<float> switchLongW, switchShortW;
    for (const auto& s : state.barSwitches) {
        switchLongW.push_back(kTrack + kSwitchPad + MeasureText(s.label, uiSmallFormat_.Get()));
        switchShortW.push_back(kTrack + kSwitchPad + MeasureText(s.shortLabel, uiSmallFormat_.Get()));
        longTotal += switchLongW.back() + kGap;
        shortTotal += switchShortW.back() + kGap;
    }

    // Use full shortcuts ("Ctrl+Alt+F1") if they all fit, otherwise just "F1", and finally squeeze the tabs.
    const bool useLong = longTotal <= maxWidth;
    const float total = useLong ? longTotal : shortTotal;
    const float squeeze = total > maxWidth ? std::max(0.2f, maxWidth / total) : 1.0f;
    state.barContentWidth = std::min(total, maxWidth);
    state.barWidth = std::clamp(minWidth, state.barContentWidth, maxWidth);

    float x = kMargin + (state.barWidth - state.barContentWidth) * 0.5f;
    auto placeArrow = [&](int a) {
        RenderState::BarArrow& arrow = a == 0 ? state.scrollLeft : state.scrollRight;
        if (!useLong) arrow.badge = arrowShort[a];
        arrow.badgeWidth = useLong ? arrowLongW[a] : arrowShortW[a];
        const float w = (arrow.badgeWidth + arrowGlyphW + kPadding) * squeeze;
        arrow.rect = RectF{x, 4.0f, x + w, kTabBarHeight};
        x += w + kGap * squeeze;
    };
    if (scrolls) placeArrow(0);
    for (size_t i = firstShown; i < lastShown; ++i) {
        BarItem& it = state.barItems[i];
        if (!useLong) it.badge = shortBadges[i];
        it.badgeWidth = useLong ? longW[i] : shortW[i];
        float w = (it.badgeWidth + labelW[i] + kPadding) * squeeze;
        it.rect = RectF{x, 4.0f, x + w, kTabBarHeight};
        state.sectionHits.push_back({i, it.rect});
        x += w + kGap * squeeze;
    }
    if (scrolls) placeArrow(1);
    for (size_t i = 0; i < state.barMarks.size(); ++i) {
        state.barMarks[i].rect = RectF{x, 9.0f, x + markW[i] * squeeze, kTabBarHeight - 5.0f};
        x += (markW[i] + kGap) * squeeze;
    }
    for (size_t i = 0; i < state.barSwitches.size(); ++i) {
        auto& s = state.barSwitches[i];
        s.shown = useLong ? s.label : s.shortLabel;
        const float w = (useLong ? switchLongW[i] : switchShortW[i]) * squeeze;
        s.rect = RectF{x, 6.0f, x + w, kTabBarHeight - 2.0f};
        x += w + kGap * squeeze;
    }

    if (state.overlay != OverlayMode::SectionMenu) return;
    const float rowH = 28.0f, pad = 6.0f, top = kTabBarHeight + 2.0f;
    // Wide enough for its longest row, laid out as DrawSectionMenu does: folders are shown in full.
    float boxW = 380.0f;
    for (const OverlayItem& item : state.overlayItems) {
        float w = MeasureText(Utf8ToWide(item.label), uiFormat_.Get()) + 2.0f * pad + 26.0f + 14.0f;
        if (!item.badge.empty()) w += MeasureText(Utf8ToWide(item.badge), uiSmallFormat_.Get()) + 10.0f;
        if (item.elevated) w += MeasureText(L"ADMIN", uiSmallFormat_.Get()) + 16.0f;
        if (item.production) w += MeasureText(L"PROD", uiSmallFormat_.Get()) + 16.0f;
        if (!item.iconFile.empty()) w += 22.0f;
        if (item.actionId == "switchTab") w += 20.0f;
        boxW = std::max(boxW, w);
    }
    boxW = std::min(boxW, state.barWidth - 16.0f);
    float anchor = state.menuSection < count ? state.barItems[state.menuSection].rect.left : kMargin;
    float left = std::max(8.0f, std::min(anchor, state.barWidth - boxW - 8.0f));
    int items = static_cast<int>(state.overlayItems.size());
    const int fit = static_cast<int>((maxHeight - top - 2.0f * pad - 8.0f) / rowH);
    const MenuView menu = MenuShown(state.menuScroll, items, fit, state.overlaySelected);
    const int first = state.menuScroll = menu.first, shown = menu.shown;
    const float rowsTop = top + pad + (menu.scrolls ? rowH : 0.0f), rowsBottom = rowsTop + shown * rowH;
    state.menuRect = RectF{left, top, left + boxW, rowsBottom + (menu.scrolls ? rowH : 0.0f) + pad};
    if (menu.scrolls) {
        state.menuMore[0] = RectF{left + pad, top + pad, left + boxW - pad, rowsTop - 2.0f};
        state.menuMore[1] = RectF{left + pad, rowsBottom, left + boxW - pad, rowsBottom + rowH - 2.0f};
    }
    for (int row = 0; row < shown; ++row) {
        float y = rowsTop + row * rowH;
        RectF r{left + pad, y, left + boxW - pad, y + rowH - 2.0f};
        RectF closeR{};
        if (state.overlayItems[static_cast<size_t>(first + row)].actionId == "switchTab") {
            closeR = RectF{r.right - 26.0f, r.top, r.right, r.bottom};
        }
        state.menuHits.push_back({first + row, r, closeR});
    }
}

void Renderer::RenderBar(const RenderState& state) {
    if (!EnsureDeviceResources() || !state.settings) return;
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    rt_->BeginDraw();
    rt_->Clear(RgbToD2D(ui.barBg));
    if (uiFormat_ && uiSmallFormat_) {
        rt_->SetTransform(D2D1::Matrix3x2F::Translation(0.0f, -state.barShift));
        DrawTabBar(state);
        if (state.overlay == OverlayMode::SectionMenu) DrawSectionMenu(state);
    }
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Renderer::DrawTabBar(const RenderState& state) {
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    for (const auto& mark : state.barMarks) {
        const RectF& r = mark.rect;
        if (r.right <= r.left) continue;
        brush_->SetColor(RgbToD2D(mark.color));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 9.0f, 9.0f), brush_.Get());
        brush_->SetColor(RgbToD2D(0xFFFFFF, 0.75f));
        const float mid = (r.top + r.bottom) / 2.0f;
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.left + 11.0f, mid), 3.5f, 3.5f), brush_.Get());
        brush_->SetColor(RgbToD2D(0xFFFFFF));
        rt_->DrawText(mark.label.c_str(), static_cast<UINT32>(mark.label.size()), uiSmallFormat_.Get(),
                      D2D1::RectF(r.left + 19.0f, r.top + 3.0f, r.right, r.bottom), brush_.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    // Switches: a pill-shaped track with its knob to the right and lit when on, then the label.
    for (const auto& s : state.barSwitches) {
        const RectF& r = s.rect;
        if (r.right <= r.left) continue;
        const float mid = (r.top + r.bottom) / 2.0f, left = r.left + 4.0f;
        const D2D1_RECT_F track = D2D1::RectF(left, mid - 7.0f, left + 26.0f, mid + 7.0f);
        brush_->SetColor(RgbToD2D(s.on ? ui.switchOnTrack : ui.switchOffTrack));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(track, 7.0f, 7.0f), brush_.Get());
        if (ui.isHighContrast) {
            brush_->SetColor(RgbToD2D(s.on ? ui.switchOnTrack : 0xFFFFFF));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(track, 7.0f, 7.0f), brush_.Get(), 1.5f);
        }
        brush_->SetColor(RgbToD2D(s.on ? ui.switchOnKnob : ui.switchOffKnob, s.on || ui.isHighContrast ? 1.0f : 0.85f));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(s.on ? left + 19.0f : left + 7.0f, mid), 5.0f, 5.0f), brush_.Get());
        brush_->SetColor(RgbToD2D(ui.switchText, s.on || ui.isHighContrast ? 1.0f : 0.85f));
        rt_->DrawText(s.shown.c_str(), static_cast<UINT32>(s.shown.size()), uiSmallFormat_.Get(),
                      D2D1::RectF(left + 32.0f, mid - 8.0f, r.right, mid + 9.0f), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    // The scrolling arrows: a badge for the key and a triangle, dimmed at the end.
    for (int a = 0; a < 2; ++a) {
        const RenderState::BarArrow& arrow = a == 0 ? state.scrollLeft : state.scrollRight;
        const RectF& r = arrow.rect;
        if (r.right <= r.left) continue;
        const float alpha = arrow.enabled ? 1.0f : 0.4f;
        const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 5.0f, 5.0f);
        brush_->SetColor(RgbToD2D(ui.tabInactiveBg, alpha));
        rt_->FillRoundedRectangle(box, brush_.Get());
        if (ui.tabBorderWidth > 0.0f) {
            brush_->SetColor(RgbToD2D(ui.tabInactiveBorder, alpha));
            rt_->DrawRoundedRectangle(box, brush_.Get(), ui.tabBorderWidth);
        }
        rt_->PushAxisAlignedClip(D2D1::RectF(r.left, r.top, r.right, r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        float glyphLeft = r.left + 8.0f;
        if (!arrow.badge.empty()) {
            const float badgeRight = r.left + arrow.badgeWidth;
            glyphLeft = badgeRight + 6.0f;
            const D2D1_ROUNDED_RECT bRect =
                D2D1::RoundedRect(D2D1::RectF(r.left + 6.0f, r.top + 7.0f, badgeRight, r.bottom - 5.0f), 3.0f, 3.0f);
            brush_->SetColor(RgbToD2D(ui.badgeInactiveBg, alpha));
            rt_->FillRoundedRectangle(bRect, brush_.Get());
            if (ui.isHighContrast) {
                brush_->SetColor(RgbToD2D(0xFFFFFF, alpha));
                rt_->DrawRoundedRectangle(bRect, brush_.Get(), 1.0f);
            }
            brush_->SetColor(RgbToD2D(ui.badgeText, alpha));
            rt_->DrawText(arrow.badge.c_str(), static_cast<UINT32>(arrow.badge.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(r.left + 8.5f, r.top + 8.0f, badgeRight + 4.0f, r.bottom - 5.0f), brush_.Get());
        }
        const std::wstring glyph = a == 0 ? L"\x25C0" : L"\x25B6";
        brush_->SetColor(RgbToD2D(ui.tabInactiveText, arrow.enabled ? 1.0f : 0.4f));
        rt_->DrawText(glyph.c_str(), static_cast<UINT32>(glyph.size()), uiFormat_.Get(),
                      D2D1::RectF(glyphLeft, r.top + 7.0f, r.right, r.bottom - 3.0f), brush_.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (arrow.bell || arrow.activity) {
            brush_->SetColor(RgbToD2D(arrow.bell ? 0xF1C40F : 0x3498DB));
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.right - 9.0f, (r.top + r.bottom) * 0.5f), 4.0f, 4.0f),
                             brush_.Get());
        }
        rt_->PopAxisAlignedClip();
    }
    for (size_t i = 0; i < state.barItems.size(); ++i) {
        const BarItem& it = state.barItems[i];
        const RectF& tr = it.rect;
        if (tr.right <= tr.left) continue;  // scrolled out of view
        bool menuOpen = state.overlay == OverlayMode::SectionMenu && state.menuSection == i;
        bool lit = it.active || menuOpen;
        brush_->SetColor(RgbToD2D(lit ? ui.tabActiveBg : ui.tabInactiveBg));
        const D2D1_ROUNDED_RECT tabRect = D2D1::RoundedRect(D2D1::RectF(tr.left, tr.top, tr.right, tr.bottom), 5.0f, 5.0f);
        rt_->FillRoundedRectangle(tabRect, brush_.Get());
        if (ui.tabBorderWidth > 0.0f) {
            brush_->SetColor(RgbToD2D(lit ? ui.tabActiveBorder : ui.tabInactiveBorder));
            rt_->DrawRoundedRectangle(tabRect, brush_.Get(), lit && ui.isHighContrast ? 2.0f : ui.tabBorderWidth);
        }

        // Accent strip, dimmed while the section has no open sessions. The section holding the session in use is
        // outlined in its colour, with a taller strip, so it can be told apart at a glance.
        const uint32_t accentCol = ui.isHighContrast && lit ? 0xFFFF00 : it.color;
        if (it.active) {
            brush_->SetColor(RgbToD2D(accentCol));
            rt_->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(tr.left + 1.0f, tr.top + 1.0f, tr.right - 1.0f, tr.bottom - 1.0f), 4.5f, 4.5f),
                brush_.Get(), 2.0f);
        }
        brush_->SetColor(RgbToD2D(accentCol, it.open || ui.isHighContrast ? 1.0f : 0.35f));
        rt_->FillRectangle(D2D1::RectF(tr.left + 4.0f, tr.top, tr.right - 4.0f, tr.top + (it.active ? 5.0f : 3.0f)),
                           brush_.Get());

        rt_->PushAxisAlignedClip(D2D1::RectF(tr.left, tr.top, tr.right, tr.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        float labelLeft = tr.left + 8.0f;
        if (!it.badge.empty()) {
            float badgeRight = tr.left + it.badgeWidth;
            labelLeft = badgeRight + 6.0f;
            const D2D1_ROUNDED_RECT bRect =
                D2D1::RoundedRect(D2D1::RectF(tr.left + 6.0f, tr.top + 7.0f, badgeRight, tr.bottom - 5.0f), 3.0f, 3.0f);
            brush_->SetColor(RgbToD2D(lit ? (ui.isHighContrast ? 0xFFFF00 : it.color) : ui.badgeInactiveBg));
            rt_->FillRoundedRectangle(bRect, brush_.Get());
            if (ui.isHighContrast && !lit) {
                brush_->SetColor(RgbToD2D(0xFFFFFF));
                rt_->DrawRoundedRectangle(bRect, brush_.Get(), 1.0f);
            }
            brush_->SetColor(RgbToD2D(ui.isHighContrast && lit ? 0x000000 : ui.badgeText));
            rt_->DrawText(it.badge.c_str(), static_cast<UINT32>(it.badge.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(tr.left + 8.5f, tr.top + 8.0f, badgeRight + 4.0f, tr.bottom - 5.0f), brush_.Get());
        }
        if (it.iconResId != 0) {
            constexpr float kIconSize = 16.0f;
            if (ID2D1Bitmap* iconBmp = ResourceIconBitmap(it.iconResId)) {
                const float iconTop = tr.top + 3.0f + ((tr.bottom - (tr.top + 3.0f)) - kIconSize) * 0.5f;
                const float iconAlpha = it.open || lit || ui.isHighContrast ? 1.0f : 0.85f;
                rt_->DrawBitmap(iconBmp, D2D1::RectF(labelLeft, iconTop, labelLeft + kIconSize, iconTop + kIconSize),
                                iconAlpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }
            labelLeft += kIconSize + 5.0f;
        }
        uint32_t textColor = lit ? ui.tabActiveText : ui.tabInactiveText;
        brush_->SetColor(RgbToD2D(textColor, it.open || lit || ui.isHighContrast ? 1.0f : 0.75f));
        rt_->DrawText(it.label.c_str(), static_cast<UINT32>(it.label.size()), uiFormat_.Get(),
                      D2D1::RectF(labelLeft, tr.top + 7.0f, tr.right, tr.bottom - 3.0f), brush_.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);

        // Progress one of its sessions reports, along the bottom of the tab.
        if (it.progressState) DrawProgress(it.progressState, it.progressValue, tr.left + 4.0f, tr.right - 4.0f, tr.bottom - 3.0f, 2.0f);

        // Dot for a bell or new output in one of the section's background sessions.
        if (it.bell || it.activity) {
            brush_->SetColor(RgbToD2D(it.bell ? 0xF1C40F : 0x3498DB));
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tr.right - 9.0f, (tr.top + tr.bottom) * 0.5f), 4.0f, 4.0f),
                             brush_.Get());
        }
        rt_->PopAxisAlignedClip();
    }
}

void Renderer::DrawProgress(int state, int value, float left, float right, float y, float height) {
    if (state == 0 || right <= left) return;
    const uint32_t color = state == 2 ? 0xEF4444 : state == 4 ? 0xEAB308 : state == 3 ? 0x38BDF8 : 0x22C55E;
    brush_->SetColor(RgbToD2D(color, 0.25f));
    rt_->FillRectangle(D2D1::RectF(left, y, right, y + height), brush_.Get());
    brush_->SetColor(RgbToD2D(color));
    const float width = right - left;
    if (state == 3) {
        // Busy without a percentage: a piece that moves along.
        const float piece = width * 0.25f;
        const float at = static_cast<float>((GetTickCount64() / 40) % 100) / 100.0f * (width + piece) - piece;
        rt_->FillRectangle(D2D1::RectF(left + std::max(0.0f, at), y, left + std::min(width, at + piece), y + height), brush_.Get());
    } else {
        rt_->FillRectangle(D2D1::RectF(left, y, left + width * static_cast<float>(std::clamp(value, 0, 100)) / 100.0f, y + height),
                           brush_.Get());
    }
}

// Draws the underline style in `attrs` from left to right. Patterns are laid out from the start of the line, so that
// they carry on smoothly when a line's text is drawn in several pieces.
void Renderer::DrawUnderline(uint16_t attrs, float left, float right, float baseline) {
    const float x0 = left;
    auto line = [&](float y, ID2D1StrokeStyle* style) {
        rt_->DrawLine(D2D1::Point2F(left, y), D2D1::Point2F(right, y), brush_.Get(), 1.0f, style);
    };
    if (attrs & kCurlyUnderline) {
        // A wave one cell long and two pixels high, made of quadratic curves.
        const float period = std::max(4.0f, cellWidth_), amp = 1.5f, mid = baseline - 0.5f;
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(d2dFactory_->CreatePathGeometry(path.GetAddressOf())) || FAILED(path->Open(sink.GetAddressOf()))) {
            line(baseline, nullptr);
            return;
        }
        // Start on a crest of the pattern, measured from the line's left end (x0 is a whole number of cells from it).
        const float half = period / 2.0f;
        float x = x0;
        bool up = true;
        sink->BeginFigure(D2D1::Point2F(x, mid), D2D1_FIGURE_BEGIN_HOLLOW);
        while (x < right - 0.01f) {
            const float next = std::min(x + half, right);
            const float t = (next - x) / half;  // shorter last piece
            sink->AddQuadraticBezier(
                D2D1::QuadraticBezierSegment(D2D1::Point2F(x + (next - x) / 2.0f, mid + (up ? -2.0f : 2.0f) * amp * t),
                                             D2D1::Point2F(next, mid)));
            x = next;
            up = !up;
        }
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        rt_->DrawGeometry(path.Get(), brush_.Get(), 1.0f);
        return;
    }
    if (attrs & (kDottedUnderline | kDashedUnderline)) {
        ComPtr<ID2D1StrokeStyle>& style = (attrs & kDottedUnderline) ? dottedStroke_ : dashedStroke_;
        if (!style) {
            // In units of the line's width: dots of 1 with gaps of 1; dashes of 3 with gaps of 2.
            const float dots[] = {1.0f, 1.0f}, dashes[] = {3.0f, 2.0f};
            const float* pattern = (attrs & kDottedUnderline) ? dots : dashes;
            const auto props = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                           D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10.0f,
                                                           D2D1_DASH_STYLE_CUSTOM, 0.0f);
            d2dFactory_->CreateStrokeStyle(props, pattern, 2, style.GetAddressOf());
        }
        line(baseline, style.Get());
        return;
    }
    line(baseline, nullptr);
    if (attrs & kDoubleUnderline) line(baseline - 2.0f, nullptr);
}

// Drop-down under the section's tab: its open sessions, then the profiles that start new ones.
void Renderer::DrawSectionMenu(const RenderState& state) {
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    const RectF& m = state.menuRect;
    brush_->SetColor(RgbToD2D(ui.menuBg));
    rt_->FillRectangle(D2D1::RectF(m.left, m.top, m.right, m.bottom), brush_.Get());
    uint32_t accent = state.menuSection < state.sections.size() ? state.sections[state.menuSection].color : 0x3B82F6;
    brush_->SetColor(RgbToD2D(ui.menuBorderOverride ? ui.menuBorderOverride : accent));
    rt_->DrawRectangle(D2D1::RectF(m.left + 0.75f, m.top + 0.75f, m.right - 0.75f, m.bottom - 0.75f), brush_.Get(),
                       ui.menuBorderWidth);

    const int above = state.menuScroll;
    const int below = static_cast<int>(state.overlayItems.size()) - above - static_cast<int>(state.menuHits.size());
    for (int end = 0; end < 2; ++end) {
        const RectF& r = state.menuMore[end];
        const int more = end == 0 ? above : below;
        if (r.width() <= 0.0f || more <= 0) continue;
        const std::wstring text = (end == 0 ? L"\u25B2  " : L"\u25BC  ") + std::to_wstring(more) + L" more";
        brush_->SetColor(RgbToD2D(ui.menuMutedText));
        rt_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), uiSmallFormat_.Get(),
                      D2D1::RectF(r.left + 8.0f, r.top + 5.0f, r.right, r.bottom), brush_.Get());
    }

    for (const auto& hit : state.menuHits) {
        size_t index = static_cast<size_t>(hit.itemIndex);
        if (index >= state.overlayItems.size()) continue;  // The menu has changed since it was laid out.
        const OverlayItem& item = state.overlayItems[index];
        const RectF& r = hit.rect;
        bool session = item.actionId == "switchTab", hint = item.actionId == "hint";
        const bool selected = (hit.itemIndex == state.overlaySelected && !hint);

        // Separate open sessions from the entries that start new ones.
        if (index > 0 && !session && state.overlayItems[index - 1].actionId == "switchTab") {
            brush_->SetColor(RgbToD2D(ui.menuSeparator));
            rt_->DrawLine(D2D1::Point2F(r.left, r.top - 1.0f), D2D1::Point2F(r.right, r.top - 1.0f), brush_.Get(), 1.0f);
        }
        if (selected) {
            brush_->SetColor(RgbToD2D(ui.menuSelection, ui.menuSelectionAlpha));
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 4.0f, 4.0f), brush_.Get());
        }
        const uint32_t menuAccent = ui.isHighContrast ? 0xFFFF00 : accent;
        if (item.current) {
            // In high contrast the selection is the accent's yellow: there the bar takes the selected text's colour.
            brush_->SetColor(RgbToD2D(selected && ui.isHighContrast ? ui.menuSelectedMutedText : menuAccent));
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(r.left + 1.0f, r.top + 3.0f, r.left + 5.0f, r.bottom - 3.0f), 2.0f, 2.0f),
                brush_.Get());
        }
        const uint32_t mutedCol = selected ? ui.menuSelectedMutedText : ui.menuMutedText;
        if (index < 9 && !hint) {
            std::wstring number = std::to_wstring(index + 1);
            brush_->SetColor(RgbToD2D(mutedCol));
            rt_->DrawText(number.c_str(), static_cast<UINT32>(number.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(r.left + 8.0f, r.top + 5.0f, r.left + 22.0f, r.bottom), brush_.Get());
        }
        float badgeW = 0.0f;
        float contentRight = session ? r.right - 26.0f : r.right - 6.0f;
        std::wstring badge = Utf8ToWide(item.badge);
        if (!badge.empty()) {
            badgeW = MeasureText(badge, uiSmallFormat_.Get()) + 10.0f;
            brush_->SetColor(RgbToD2D(item.current && !selected ? menuAccent : mutedCol));
            rt_->DrawText(badge.c_str(), static_cast<UINT32>(badge.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(contentRight - badgeW, r.top + 5.0f, contentRight, r.bottom), brush_.Get());
        }
        float labelLeft = r.left + (hint ? 8.0f : 26.0f);
        if (item.elevated) {
            const std::wstring tag = L"ADMIN";
            const float tagW = MeasureText(tag, uiSmallFormat_.Get()) + 10.0f;
            brush_->SetColor(RgbToD2D(kElevatedColor));
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(labelLeft, r.top + 4.0f, labelLeft + tagW, r.bottom - 4.0f), 3.0f, 3.0f),
                brush_.Get());
            brush_->SetColor(RgbToD2D(0xFFFFFF));
            rt_->DrawText(tag.c_str(), static_cast<UINT32>(tag.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(labelLeft + 5.0f, r.top + 5.0f, labelLeft + tagW, r.bottom), brush_.Get());
            labelLeft += tagW + 6.0f;
        }
        if (item.production) {
            const std::wstring tag = L"PROD";
            const float tagW = MeasureText(tag, uiSmallFormat_.Get()) + 10.0f;
            brush_->SetColor(RgbToD2D(kProductionBadge));
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(labelLeft, r.top + 4.0f, labelLeft + tagW, r.bottom - 4.0f), 3.0f, 3.0f),
                brush_.Get());
            brush_->SetColor(RgbToD2D(0xFFFFFF));
            rt_->DrawText(tag.c_str(), static_cast<UINT32>(tag.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(labelLeft + 5.0f, r.top + 5.0f, labelLeft + tagW, r.bottom), brush_.Get());
            labelLeft += tagW + 6.0f;
        }
        if (!item.iconFile.empty()) {
            constexpr float kIconSize = 16.0f;
            if (ID2D1Bitmap* icon = FileIconBitmap(item.iconFile)) {
                const float top = (r.top + r.bottom - kIconSize) * 0.5f;
                rt_->DrawBitmap(icon, D2D1::RectF(labelLeft, top, labelLeft + kIconSize, top + kIconSize), 1.0f,
                                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                labelLeft += kIconSize + 6.0f;
            }
        }
        std::wstring label = Utf8ToWide(item.label);
        brush_->SetColor(RgbToD2D(hint ? ui.menuMutedText : (selected ? ui.menuSelectedText : ui.menuText)));
        DrawWhole(label, RectF{labelLeft, r.top + 4.0f, contentRight - badgeW - 6.0f, r.bottom});
        if (session) {
            brush_->SetColor(RgbToD2D(mutedCol));
            rt_->DrawText(L"\x00D7", 1, uiFormat_.Get(),
                          D2D1::RectF(r.right - 17.0f, r.top + 4.0f, r.right, r.bottom), brush_.Get());
        }
    }
}

void Renderer::DrawHostClock(const RenderState& state, const Profile& prof, const RectF& content, bool production) {
    if (!clockFormat_) return;
    const std::string tz = EffectiveTimezone(prof.timezone, std::string());
    if (tz.empty()) return;  // no timezone given for this host
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    const std::string text = FormatTimezoneClockBadge(now, tz);
    if (text.empty()) return;
    const std::wstring wtext = Utf8ToWide(text);
    const RectF box = PlaceHostClock(content, MeasureText(wtext, clockFormat_.Get()) + 32.0f, 48.0f);
    if (box.width() <= 0.0f) return;  // the pane is too small for it
    hostClockMinute_ = now / 60;
    // Where it is in the window (the panes may be drawn shifted), for the mouse to be measured against.
    hostClocks_.push_back({box.left, box.top - state.paneShift, box.right, box.bottom - state.paneShift});
    if (HostClockHidden(hostClocks_.back(), state.mouseX, state.mouseY)) return;  // out of the way of the mouse
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(box.left, box.top, box.right, box.bottom), 8.0f, 8.0f);
    brush_->SetColor(RgbToD2D(production ? 0x7F1D1D : ui.paneHeaderInactiveBg, ui.isHighContrast ? 1.0f : 0.88f));
    rt_->FillRoundedRectangle(pill, brush_.Get());
    brush_->SetColor(RgbToD2D(production ? kProductionAccent : ui.divider, 0.9f));
    rt_->DrawRoundedRectangle(pill, brush_.Get(), 1.5f);
    brush_->SetColor(RgbToD2D(production ? 0xFFFFFF : ui.paneHeaderActiveText));
    rt_->DrawText(wtext.c_str(), static_cast<UINT32>(wtext.size()), clockFormat_.Get(),
                  D2D1::RectF(box.left, box.top, box.right, box.bottom), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Renderer::DrawPane(RenderState& state, PaneSession* pane, const RectF& bounds, bool isActive, bool isZoomed,
                        bool isBroadcast) {
    if (!pane) return;
    const Settings& cfg = *state.settings;
    const Profile& prof = pane->profile();
    const ColorScheme& scheme = cfg.SchemeFor(prof);

    SetPaneFont(cfg, prof, state.fontZoomDelta);

    // Pane background.
    float bgAlpha = static_cast<float>(cfg.opacity);
    brush_->SetColor(RgbToD2D(scheme.background, bgAlpha));
    rt_->FillRectangle(D2D1::RectF(bounds.left, bounds.top, bounds.right, bounds.bottom), brush_.Get());

    // A picture behind the text, over the background, under the header.
    if (const BackgroundImage bg = BackgroundFor(cfg, prof); !bg.path.empty() && bg.opacity > 0) {
        if (ID2D1Bitmap* bitmap = BackgroundBitmap(bg.path)) {
            // At its own pixels (not the file's DPI) for "none".
            const D2D1_SIZE_U px = bitmap->GetPixelSize();
            const float scale = 96.0f / (dpiX_ > 0 ? dpiX_ : 96.0f);
            const RectF area{bounds.left, bounds.top + kPaneHeaderHeight, bounds.right, bounds.bottom};
            const RectF to = BackgroundImageRect(area, px.width * scale, px.height * scale, bg.stretch);
            rt_->PushAxisAlignedClip(D2D1::RectF(area.left, area.top, area.right, area.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
            rt_->DrawBitmap(bitmap, D2D1::RectF(to.left, to.top, to.right, to.bottom), static_cast<float>(bg.opacity),
                            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            rt_->PopAxisAlignedClip();
        }
    }

    // Header strip showing session type badge (LOCAL / WSL / SSH / SERIAL), production warning, title, CWD, and clock.
    const UiPalette ui = UiPaletteFor(cfg.theme);
    const bool production = prof.production;
    uint32_t headerBg = production ? (isActive ? kProductionBgActive : kProductionBgInactive)
                                   : (isActive ? ui.paneHeaderActiveBg : ui.paneHeaderInactiveBg);
    brush_->SetColor(RgbToD2D(headerBg));
    rt_->FillRectangle(D2D1::RectF(bounds.left, bounds.top, bounds.right, bounds.top + kPaneHeaderHeight),
                       brush_.Get());
    if (production) {
        brush_->SetColor(RgbToD2D(kProductionBorder));
        rt_->DrawLine(D2D1::Point2F(bounds.left, bounds.top + kPaneHeaderHeight - 1.0f),
                      D2D1::Point2F(bounds.right, bounds.top + kPaneHeaderHeight - 1.0f), brush_.Get(), 1.5f);
    } else if (ui.paneHeaderDivider != 0) {
        brush_->SetColor(RgbToD2D(ui.paneHeaderDivider));
        rt_->DrawLine(D2D1::Point2F(bounds.left, bounds.top + kPaneHeaderHeight - 0.5f),
                      D2D1::Point2F(bounds.right, bounds.top + kPaneHeaderHeight - 0.5f), brush_.Get(), 1.0f);
    }

    // Progress the program reports, along the bottom of the header.
    DrawProgress(pane->terminal().progressState(), pane->terminal().progressValue(), bounds.left, bounds.right,
                 bounds.top + kPaneHeaderHeight - 2.0f, 2.0f);

    const bool elevated = pane->isElevated();
    uint32_t kindCol = elevated ? kElevatedColor : prof.hasTabColor ? prof.tabColor : KindBadgeColor(prof.kind);
    brush_->SetColor(RgbToD2D(kindCol));
    rt_->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(bounds.left + 6.0f, bounds.top + 4.0f, bounds.left + 58.0f,
                                      bounds.top + kPaneHeaderHeight - 4.0f),
                          3.0f, 3.0f),
        brush_.Get());

    if (uiSmallFormat_) {
        std::wstring kindText = elevated ? L"ADMIN" : Utf8ToWide(Upper(prof.kind));
        brush_->SetColor(RgbToD2D(0xFFFFFF));
        rt_->DrawText(kindText.c_str(), static_cast<UINT32>(kindText.size()), uiSmallFormat_.Get(),
                      D2D1::RectF(bounds.left + 10.0f, bounds.top + 4.0f, bounds.left + 56.0f,
                                  bounds.top + kPaneHeaderHeight),
                      brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

        float textLeft = bounds.left + 64.0f;
        if (production) {
            const std::wstring prodTag = L"\x26A0 PRODUCTION";
            const float prodW = MeasureText(prodTag, uiSmallFormat_.Get()) + 12.0f;
            const D2D1_ROUNDED_RECT prodPill = D2D1::RoundedRect(
                D2D1::RectF(textLeft, bounds.top + 3.0f, textLeft + prodW, bounds.top + kPaneHeaderHeight - 3.0f),
                3.0f, 3.0f);
            brush_->SetColor(RgbToD2D(kProductionBadge));
            rt_->FillRoundedRectangle(prodPill, brush_.Get());
            brush_->SetColor(RgbToD2D(kProductionAccent));
            rt_->DrawRoundedRectangle(prodPill, brush_.Get(), 1.0f);
            brush_->SetColor(RgbToD2D(0xFFFFFF));
            rt_->DrawText(prodTag.c_str(), static_cast<UINT32>(prodTag.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(textLeft + 6.0f, bounds.top + 4.0f, textLeft + prodW,
                                      bounds.top + kPaneHeaderHeight),
                          brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            textLeft += prodW + 8.0f;
        }

        float textRight = bounds.right - 8.0f;
        const std::string pIcon = ProfileIcon(cfg.ActiveIcons(), prof.name, prof.section, prof.kind, prof.icon);
        std::string info = (pIcon.empty() ? std::string() : pIcon + " ") + pane->DisplayTitle();
        if (!pane->terminal().workingDirectory().empty()) info += "  \xE2\x80\x94  " + pane->terminal().workingDirectory();
        if (pane->isRecording()) info += "  [REC]";
        if (isZoomed) info += "  [ZOOMED]";
        if (isBroadcast) info += "  [BROADCAST]";
        if (state.privacyMode) info += "  [PRIVACY]";
        // How the last command that finished went: its exit code and how long it took.
        const auto& marks = pane->terminal().commandMarks();
        for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
            if (it->endLine < 0) continue;
            if (const std::string outcome = OutcomeText(*it); !outcome.empty()) info += "  (" + outcome + ")";
            break;
        }
        std::wstring winfo = Utf8ToWide(info);
        brush_->SetColor(RgbToD2D(production ? 0xFFFFFF : (isActive ? ui.paneHeaderActiveText : ui.paneHeaderInactiveText)));
        rt_->DrawText(winfo.c_str(), static_cast<UINT32>(winfo.size()), uiSmallFormat_.Get(),
                      D2D1::RectF(textLeft, bounds.top + 4.0f, textRight, bounds.top + kPaneHeaderHeight),
                      brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }

    // Terminal grid area.
    RectF content = PaneContentRect(bounds, static_cast<float>(cfg.padding));
    rt_->PushAxisAlignedClip(D2D1::RectF(content.left, content.top, content.right, content.bottom),
                             D2D1_ANTIALIAS_MODE_ALIASED);

    const Terminal& term = pane->terminal();
    const std::vector<ViewRow> view = pane->ViewRows();
    int cols = term.cols();
    int cursorRow = -1;
    // A solid, blinking cursor only where typing goes: the active pane while the terminal has the keyboard.
    const bool typingHere = isActive && state.keyboardFocus;
    // Elsewhere, a cursor the program draws itself (as one character in inverse video, having hidden the real one)
    // becomes an empty box too: that character drawn plainly, and the box around it below; or, if the program stopped
    // drawing it on losing the keyboard, the box where it was.
    int64_t drawnCursorLine = -1;
    int drawnCursorCol = -1;
    if (!PlaceDrawnCursor(term, typingHere, pane->drawnCursor, drawnCursorLine, drawnCursorCol) ||
        pane->scrollOffset() != 0)
        drawnCursorLine = -1;
    auto isDrawnCursor = [&](int64_t abs, int col) { return abs == drawnCursorLine && col == drawnCursorCol; };

    // Only rows that fit are drawn; the panes are sized so that that is all of them (see PaneGrid.h).
    const int drawnRows = DrawnRows(content, cellHeight_, static_cast<int>(view.size()));
    for (int row = 0; row < drawnRows; ++row) {
        float y = content.top + row * cellHeight_;
        if (view[static_cast<size_t>(row)].hidden > 0) {
            // A folded command's output: one row saying so, drawn selected when a selection takes in what it hides (a
            // copy then holds those lines).
            const int64_t hidden = view[static_cast<size_t>(row)].hidden;
            const int64_t firstHidden = view[static_cast<size_t>(row)].line;
            const bool selected = pane->IsCellSelected(firstHidden, 0) || pane->IsCellSelected(firstHidden + hidden - 1, 0);
            if (selected) brush_->SetColor(RgbToD2D(scheme.selection, 0.85f));
            else brush_->SetColor(RgbToD2D(scheme.foreground, 0.07f));
            rt_->FillRectangle(D2D1::RectF(content.left, y, content.right, y + cellHeight_), brush_.Get());
            std::wstring outcome;
            for (const CommandMark& m : term.commandMarks())
                if (m.promptLine == view[static_cast<size_t>(row)].prompt) {
                    if (const std::string o = OutcomeText(m); !o.empty()) outcome = L" (" + Utf8ToWide(o) + L")";
                    break;
                }
            const std::wstring text = L"\x25B8 " + std::to_wstring(hidden) + L" lines of output folded" + outcome +
                                      L" \x2014 click to unfold";
            brush_->SetColor(RgbToD2D(scheme.foreground, 0.55f));
            if (termFormat_)
                rt_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), termFormat_.Get(),
                              D2D1::RectF(content.left + 2.0f, y, content.right, y + cellHeight_), brush_.Get(),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP);
            continue;
        }
        int64_t absLine = view[static_cast<size_t>(row)].line;
        if (absLine == term.screenTop() + term.cursorY()) cursorRow = row;
        const Line& line = term.GetLine(absLine);

        std::u32string privacyRow;
        if (state.privacyMode) privacyRow = MaskSensitiveLine(term.LineText(absLine, false));

        // Background spans, selection, search highlights, and regex trigger highlights.
        for (int col = 0; col < cols && col < static_cast<int>(line.cells.size()); ++col) {
            const Cell& cell = line.cells[static_cast<size_t>(col)];
            if (cell.attrs & kWideSpacer) continue;
            int spanCols = (cell.attrs & kWide) ? 2 : 1;
            float x = content.left + col * cellWidth_;
            float w = spanCols * cellWidth_;

            bool inv = (cell.attrs & kInverse) != 0 && !isDrawnCursor(absLine, col);
            Color bgCode = inv ? cell.fg : cell.bg;
            if (pane->IsCellSelected(absLine, col)) {
                brush_->SetColor(RgbToD2D(scheme.selection, 0.85f));
                rt_->FillRectangle(D2D1::RectF(x, y, x + w, y + cellHeight_), brush_.Get());
            } else if (bgCode != kDefaultColor || inv) {
                brush_->SetColor(ResolveColor(bgCode, scheme, inv, cell.attrs));
                rt_->FillRectangle(D2D1::RectF(x, y, x + w, y + cellHeight_), brush_.Get());
            }
        }

        // Regex trigger underlines/tint.
        for (const auto& th : pane->EvaluateTriggers(absLine)) {
            float tx = content.left + th.col * cellWidth_;
            float tw = th.length * cellWidth_;
            brush_->SetColor(RgbToD2D(th.color, 0.25f));
            rt_->FillRectangle(D2D1::RectF(tx, y, tx + tw, y + cellHeight_), brush_.Get());
        }

        // Search match highlight.
        for (size_t mi = 0; mi < pane->searchMatches().size(); ++mi) {
            const auto& m = pane->searchMatches()[mi];
            if (m.line != absLine) continue;
            bool cur = (static_cast<int>(mi) == pane->currentMatchIndex());
            brush_->SetColor(RgbToD2D(cur ? 0xF39C12 : 0xF1C40F, cur ? 0.75f : 0.4f));
            rt_->FillRectangle(
                D2D1::RectF(content.left + m.col * cellWidth_, y, content.left + (m.col + m.length) * cellWidth_,
                            y + cellHeight_),
                brush_.Get());
        }

        // Foreground runs grouped by identical style & color for fast DirectWrite rendering.
        int col = 0;
        while (col < cols && col < static_cast<int>(line.cells.size())) {
            const Cell& first = line.cells[static_cast<size_t>(col)];
            if ((first.attrs & kWideSpacer) || (first.attrs & kInvisible) ||
                ((first.ch == U' ' || first.ch == 0) && !(first.attrs & (kAnyUnderline | kStrike)))) {
                ++col;
                continue;
            }
            int runStart = col;
            std::wstring runText;
            while (col < cols && col < static_cast<int>(line.cells.size())) {
                const Cell& c = line.cells[static_cast<size_t>(col)];
                if (c.attrs & kWideSpacer) { ++col; continue; }
                if (c.fg != first.fg || c.bg != first.bg || c.underline != first.underline ||
                    ((c.attrs & ~(kWide | kWideSpacer)) != (first.attrs & ~(kWide | kWideSpacer))))
                    break;
                char32_t ch = (state.privacyMode && static_cast<size_t>(col) < privacyRow.size())
                                  ? privacyRow[static_cast<size_t>(col)]
                                  : (c.ch ? c.ch : U' ');
                // Glyphs outside ASCII may come from a fallback font with other advances, so they get their own run.
                bool ascii = ch < 0x80;
                if (!ascii && !runText.empty()) break;
                AppendWide(runText, ch);
                ++col;
                if (!ascii || (c.attrs & kWide)) break;  // draw wide glyphs individually to preserve grid alignment
            }
            float rx = content.left + runStart * cellWidth_;
            float rw = (col - runStart) * cellWidth_;
            bool inv = (first.attrs & kInverse) != 0 && !isDrawnCursor(absLine, runStart);
            Color fgCode = inv ? first.bg : first.fg;
            brush_->SetColor(ResolveColor(fgCode, scheme, !inv, first.attrs));
            IDWriteTextFormat* fmt = (first.attrs & kBold) ? termBoldFormat_.Get() : termFormat_.Get();
            if (fmt && !runText.empty()) {
                UINT32 len = static_cast<UINT32>(runText.size());
                ComPtr<IDWriteTextLayout> layout;
                if (SUCCEEDED(dwFactory_->CreateTextLayout(runText.c_str(), len, fmt, rw + cellWidth_, cellHeight_,
                                                           layout.GetAddressOf()))) {
                    ComPtr<IDWriteTextLayout1> layout1;
                    if (SUCCEEDED(layout.As(&layout1))) {
                        float spacing = (first.attrs & kBold) ? termBoldSpacing_ : termSpacing_;
                        layout1->SetCharacterSpacing(0.0f, spacing, 0.0f, DWRITE_TEXT_RANGE{0, len});
                    }
                    rt_->DrawTextLayout(D2D1::Point2F(rx, y), layout.Get(), brush_.Get());
                }
            }
            if (first.attrs & kAnyUnderline) {
                if (first.underline != kDefaultColor) brush_->SetColor(ResolveColor(first.underline, scheme, true, 0));
                DrawUnderline(first.attrs, rx, rx + rw, y + cellHeight_ - 2.0f);
                brush_->SetColor(ResolveColor(fgCode, scheme, !inv, first.attrs));  // for strikethrough
            }
            if (first.attrs & kStrike) {
                rt_->DrawLine(D2D1::Point2F(rx, y + cellHeight_ * 0.5f), D2D1::Point2F(rx + rw, y + cellHeight_ * 0.5f),
                              brush_.Get(), 1.0f);
            }
        }
    }

    DrawImages(term, view, content, state.privacyMode);

    // The line being typed on, and the one after it (a long command wraps), kept clear of the status message.
    if (isActive && pane->scrollOffset() == 0 && cursorRow >= 0) {
        const float top = content.top + cursorRow * cellHeight_ - state.paneShift;
        cursorLine_ = RectF{content.left, top, content.right, top + 2.0f * cellHeight_};
        haveCursorLine_ = true;
    }

    // A program's own cursor, drawn plainly above: the empty box around it.
    if (drawnCursorLine >= 0) {
        for (int row = 0; row < drawnRows; ++row) {
            if (view[static_cast<size_t>(row)].hidden > 0 || view[static_cast<size_t>(row)].line != drawnCursorLine)
                continue;
            const float cx = content.left + drawnCursorCol * cellWidth_;
            const float cy = content.top + row * cellHeight_;
            const Cell& c = term.GetLine(drawnCursorLine).cells[static_cast<size_t>(drawnCursorCol)];
            const float w = ((c.attrs & kWide) ? 2 : 1) * cellWidth_;
            brush_->SetColor(RgbToD2D(scheme.cursor, isActive ? 0.75f : 0.35f));
            rt_->DrawRectangle(D2D1::RectF(cx, cy, cx + w, cy + cellHeight_), brush_.Get(), 1.5f);
            break;
        }
    }

    // Cursor (drawn when at bottom of scrollback and cursor is visible), on the row its line is shown on: solid and
    // blinking where typing goes (typingHere), an empty box elsewhere.
    if (pane->scrollOffset() == 0 && cursorRow >= 0 && term.cursorVisible() && (!typingHere || state.cursorBlinkOn)) {
        float cx = content.left + term.cursorX() * cellWidth_;
        float cy = content.top + cursorRow * cellHeight_;
        brush_->SetColor(RgbToD2D(scheme.cursor, isActive ? 0.75f : 0.35f));
        if (typingHere) {
            rt_->FillRectangle(D2D1::RectF(cx, cy, cx + cellWidth_, cy + cellHeight_), brush_.Get());
        } else {
            rt_->DrawRectangle(D2D1::RectF(cx, cy, cx + cellWidth_, cy + cellHeight_), brush_.Get(), 1.5f);
        }
    }

    rt_->PopAxisAlignedClip();

    // Scrollbar thumb.
    int64_t totalLines = pane->ViewTotal();
    if (totalLines > term.rows()) {
        float trackTop = bounds.top + kPaneHeaderHeight + 2.0f;
        float trackH = std::max(10.0f, bounds.bottom - trackTop - 2.0f);
        float thumbH = std::max(18.0f, trackH * (static_cast<float>(term.rows()) / static_cast<float>(totalLines)));
        float maxOff = static_cast<float>(totalLines - term.rows());
        float frac = 1.0f - std::clamp(static_cast<float>(pane->scrollOffset()) / maxOff, 0.0f, 1.0f);
        float thumbY = trackTop + (trackH - thumbH) * frac;
        brush_->SetColor(RgbToD2D(0x64748B, 0.55f));
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(bounds.right - 5.0f, thumbY, bounds.right - 1.5f, thumbY + thumbH), 2.0f,
                              2.0f),
            brush_.Get());
    }

    DrawHostClock(state, prof, content, production);

    // Active pane border highlight (always high-contrast red for production sessions).
    if (production) {
        brush_->SetColor(RgbToD2D(isActive ? kProductionBorder : kProductionBgActive, isActive ? 1.0f : 0.9f));
        const float bw = isActive ? 2.0f : 1.5f;
        const float half = bw * 0.5f;
        rt_->DrawRectangle(D2D1::RectF(bounds.left + half, bounds.top + half, bounds.right - half, bounds.bottom - half),
                           brush_.Get(), bw);
    } else {
        const uint32_t activeBorder = ui.paneActiveBorderOverride ? ui.paneActiveBorderOverride : kindCol;
        brush_->SetColor(RgbToD2D(isActive ? activeBorder : ui.paneInactiveBorder,
                                  isActive || ui.isHighContrast ? 1.0f : 0.7f));
        rt_->DrawRectangle(D2D1::RectF(bounds.left + 0.5f, bounds.top + 0.5f, bounds.right - 0.5f, bounds.bottom - 0.5f),
                           brush_.Get(), isActive ? ui.paneActiveBorderWidth : ui.paneInactiveBorderWidth);
    }
}

void Renderer::DrawWhole(const std::wstring& text, const RectF& at) {
    ComPtr<IDWriteTextLayout> layout;
    if (at.width() <= 0.0f || !uiFormat_ ||
        FAILED(dwFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), uiFormat_.Get(), at.width(), at.height(),
                                            layout.GetAddressOf())))
        return;
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TEXT_METRICS m{};
    if (SUCCEEDED(layout->GetMetrics(&m)) && m.width > at.width()) {
        const float fits = std::max(0.7f, at.width() / m.width * 0.98f);
        layout->SetFontSize(uiFormat_->GetFontSize() * fits, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())});
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwFactory_->CreateEllipsisTrimmingSign(layout.Get(), ellipsis.GetAddressOf())))
            layout->SetTrimming(&trimming, ellipsis.Get());
    }
    rt_->DrawTextLayout(D2D1::Point2F(at.left, at.top), layout.Get(), brush_.Get(),
                        D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
}

// As wide as the longest of the items needs. Only that one is measured, as there can be thousands of them.
float Renderer::OverlayWidth(const RenderState& state, float width) const {
    const OverlayItem* longest = nullptr;
    for (const OverlayItem& item : state.overlayItems)
        if (!longest || item.label.size() > longest->label.size()) longest = &item;
    float boxW = 620.0f;
    if (longest && uiFormat_) boxW = std::max(boxW, MeasureText(Utf8ToWide(longest->label.substr(0, 1000)), uiFormat_.Get()) + 170.0f);
    return std::min(boxW, width - 40.0f);
}

void Renderer::DrawOverlay(const RenderState& state, float width, float height) {
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    float boxW = OverlayWidth(state, width);
    float boxX = (width - boxW) * 0.5f;
    float boxY = 48.0f;
    size_t maxRows = (state.overlay == OverlayMode::SearchBar || state.overlay == OverlayMode::RenameTab ||
                      state.overlay == OverlayMode::SaveWorkspace) ? 0 : 10;
    size_t shown = std::min(maxRows, state.overlayItems.size());
    float boxH = 44.0f + shown * 28.0f + (shown > 0 ? 8.0f : 0.0f);

    brush_->SetColor(RgbToD2D(ui.overlayBg, 0.98f));
    rt_->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(boxX, boxY, boxX + boxW, boxY + boxH), 8.0f, 8.0f), brush_.Get());
    brush_->SetColor(RgbToD2D(ui.overlayBorder, 0.95f));
    rt_->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(boxX, boxY, boxX + boxW, boxY + boxH), 8.0f, 8.0f), brush_.Get(),
        ui.overlayBorderWidth);

    std::string prefix;
    switch (state.overlay) {
        case OverlayMode::CommandPalette: prefix = "> "; break;
        case OverlayMode::NewSessionLauncher:
            prefix = "Session Launcher [" + (state.launcherFilterCategory.empty() ? "All" : state.launcherFilterCategory) +
                     " - Tab cycles type]: ";
            break;
        case OverlayMode::SearchBar: prefix = "Find (Enter/Shift+Enter): "; break;
        case OverlayMode::ClipboardHistory: prefix = "Clipboard History: "; break;
        case OverlayMode::CommandHistory: prefix = "Session Command History: "; break;
        case OverlayMode::SearchAll: prefix = "Find in All Sessions: "; break;
        case OverlayMode::RenameTab: prefix = "Rename Working Context / Tab: "; break;
        case OverlayMode::SaveWorkspace: prefix = "Save the Open Sessions as Workspace: "; break;
        case OverlayMode::ComparePanes: prefix = "Compare This Pane With: "; break;
        case OverlayMode::IconPacks: prefix = "Choose Icon Pack: "; break;
        default: break;
    }

    std::wstring prompt = Utf8ToWide(prefix + state.overlayQuery + "_");
    if (uiFormat_) {
        brush_->SetColor(RgbToD2D(ui.overlayPromptText));
        rt_->DrawText(prompt.c_str(), static_cast<UINT32>(prompt.size()), uiFormat_.Get(),
                      D2D1::RectF(boxX + 12.0f, boxY + 12.0f, boxX + boxW - 12.0f, boxY + 36.0f), brush_.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    int startIdx = std::max(0, state.overlaySelected - static_cast<int>(maxRows) + 1);
    for (size_t i = 0; i < shown; ++i) {
        size_t itemIdx = static_cast<size_t>(startIdx) + i;
        if (itemIdx >= state.overlayItems.size()) break;
        const auto& item = state.overlayItems[itemIdx];
        float ry = boxY + 42.0f + i * 28.0f;
        const bool selected = (static_cast<int>(itemIdx) == state.overlaySelected);
        const bool hovered = static_cast<int>(itemIdx) == state.overlayHover;
        if (selected || hovered) {
            // The item under the mouse is shown in a lighter shade of the selection, so it can be told from the one
            // Enter would choose.
            brush_->SetColor(RgbToD2D(ui.overlaySelection, selected ? ui.overlaySelectionAlpha : ui.overlaySelectionAlpha * 0.5f));
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(boxX + 6.0f, ry, boxX + boxW - 6.0f, ry + 26.0f), 4.0f, 4.0f),
                brush_.Get());
        }
        if (uiFormat_) {
            std::wstring wl = Utf8ToWide(item.label);
            brush_->SetColor(RgbToD2D(selected ? ui.overlaySelectedItemText : ui.overlayItemText));
            DrawWhole(wl, RectF{boxX + 14.0f, ry + 4.0f, boxX + boxW - 150.0f, ry + 26.0f});
        }
        if (uiSmallFormat_ && !item.badge.empty()) {
            std::wstring wb = Utf8ToWide(item.badge);
            brush_->SetColor(RgbToD2D(selected ? ui.overlaySelectedBadgeText : ui.overlayBadgeText));
            rt_->DrawText(wb.c_str(), static_cast<UINT32>(wb.size()), uiSmallFormat_.Get(),
                          D2D1::RectF(boxX + boxW - 145.0f, ry + 5.0f, boxX + boxW - 12.0f, ry + 26.0f), brush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
    }
    (void)height;
}

int Renderer::OverlayHit(const RenderState& state, float x, float y) const {
    if (!rt_) return kOverlayOutside;
    const float width = rt_->GetSize().width;
    // As DrawOverlay lays it out.
    const float boxW = OverlayWidth(state, width), boxX = (width - boxW) * 0.5f, boxY = 48.0f;
    const size_t maxRows = (state.overlay == OverlayMode::SearchBar || state.overlay == OverlayMode::RenameTab ||
                            state.overlay == OverlayMode::SaveWorkspace) ? 0 : 10;
    const size_t shown = std::min(maxRows, state.overlayItems.size());
    const float boxH = 44.0f + shown * 28.0f + (shown > 0 ? 8.0f : 0.0f);
    if (x < boxX || x > boxX + boxW || y < boxY || y > boxY + boxH) return kOverlayOutside;
    const float rowsTop = boxY + 42.0f;
    if (y < rowsTop || x < boxX + 6.0f || x > boxX + boxW - 6.0f) return kOverlayInside;
    const size_t row = static_cast<size_t>((y - rowsTop) / 28.0f);
    if (row >= shown) return kOverlayInside;
    const int startIdx = std::max(0, state.overlaySelected - static_cast<int>(maxRows) + 1);
    const size_t index = static_cast<size_t>(startIdx) + row;
    return index < state.overlayItems.size() ? static_cast<int>(index) : kOverlayInside;
}

void Renderer::DrawStatusBanner(const RenderState& state, const RectF& area) {
    bannerRect_ = bannerHelpRect_ = RectF{};
    if (!uiSmallFormat_ || !dwFactory_) return;
    const float helpW = 52.0f, helpH = 24.0f, helpRoom = state.statusBannerHelp ? helpW + 10.0f : 0.0f;
    const float pad = 10.0f, maxWidth = std::min(520.0f, area.width() - 24.0f);
    if (maxWidth < 2.0f * pad + 20.0f + helpRoom) return;
    // Wrapped onto up to three lines; past that, the rest cut, ending in "...".
    const std::wstring text = Utf8ToWide(state.statusBanner);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), uiSmallFormat_.Get(),
                                            maxWidth - 2.0f * pad - helpRoom,
                                            10000.0f, layout.GetAddressOf())))
        return;
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    const UINT32 lineCount = std::max<UINT32>(1, m.lineCount);
    const float lineHeight = m.height > 0.0f ? m.height / static_cast<float>(lineCount) : 15.0f;
    const UINT32 lines = std::min<UINT32>(lineCount, 3);
    if (lineCount > 3) {
        layout->SetMaxHeight(lineHeight * 3.0f);
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_WORD, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwFactory_->CreateEllipsisTrimmingSign(layout.Get(), ellipsis.GetAddressOf())))
            layout->SetTrimming(&trimming, ellipsis.Get());
    }
    // As wide as a short message needs, so it covers no more than it has to.
    const float boxW = lineCount > 1 ? maxWidth : std::min(maxWidth, m.widthIncludingTrailingWhitespace + 2.0f * pad + 2.0f + helpRoom);
    const float textH = static_cast<float>(lines) * lineHeight;
    const float boxH = std::max(textH, state.statusBannerHelp ? helpH : 0.0f) + 12.0f;
    const RectF r = PlaceBanner(area, boxW, boxH, haveCursorLine_ ? &cursorLine_ : nullptr);
    // Faded while the mouse is over it, to show what is underneath; a click there closes it.
    const float alpha = r.contains(state.mouseX, state.mouseY) ? 0.18f : 1.0f;
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    D2D1_MATRIX_3X2_F saved{};
    rt_->GetTransform(&saved);
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    const D2D1_ROUNDED_RECT bRect = D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 5.0f, 5.0f);
    brush_->SetColor(RgbToD2D(ui.bannerBg, (ui.isHighContrast ? 1.0f : 0.95f) * alpha));
    rt_->FillRoundedRectangle(bRect, brush_.Get());
    if (ui.bannerBorderWidth > 0.0f) {
        brush_->SetColor(RgbToD2D(ui.bannerBorder, alpha));
        rt_->DrawRoundedRectangle(bRect, brush_.Get(), ui.bannerBorderWidth);
    }
    brush_->SetColor(RgbToD2D(ui.bannerText, alpha));
    rt_->PushAxisAlignedClip(D2D1::RectF(r.left, r.top, r.right, r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    rt_->DrawTextLayout(D2D1::Point2F(r.left + pad, r.top + (r.bottom - r.top - textH) / 2.0f), layout.Get(), brush_.Get());
    rt_->PopAxisAlignedClip();
    if (state.statusBannerHelp) {
        // Not faded with the rest, so that it can be aimed at.
        const float top = std::floor((r.top + r.bottom - helpH) / 2.0f), left = std::floor(r.right - pad - helpW);
        bannerHelpRect_ = RectF{left, top, left + helpW, top + helpH};
        const RectF& h = bannerHelpRect_;
        const bool over = h.contains(state.mouseX, state.mouseY);
        const D2D1_ROUNDED_RECT button = D2D1::RoundedRect(D2D1::RectF(h.left + 0.5f, h.top + 0.5f, h.right - 0.5f, h.bottom - 0.5f), 4.0f, 4.0f);  // a sharp outline
        brush_->SetColor(RgbToD2D(over ? ui.bannerText : ui.bannerBg));
        rt_->FillRoundedRectangle(button, brush_.Get());
        brush_->SetColor(RgbToD2D(ui.bannerText));
        rt_->DrawRoundedRectangle(button, brush_.Get(), 1.0f);
        ComPtr<IDWriteTextLayout> label;
        if (SUCCEEDED(dwFactory_->CreateTextLayout(L"Help", 4, uiSmallFormat_.Get(), helpW, helpH, label.GetAddressOf()))) {
            label->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            label->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            brush_->SetColor(RgbToD2D(over ? ui.bannerBg : ui.bannerText));
            rt_->DrawTextLayout(D2D1::Point2F(h.left, h.top), label.Get(), brush_.Get());
        }
    }
    rt_->SetTransform(saved);
    bannerRect_ = r;
}

void Renderer::DrawFocusBanner(const RenderState& state, const RectF& area) {
    if (!uiSmallFormat_ || !dwFactory_) return;
    static const std::wstring text = L"Click here to leave Focus Mode";
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), uiSmallFormat_.Get(), 10000.0f,
                                            10000.0f, layout.GetAddressOf())))
        return;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    const float padX = 12.0f, padY = 6.0f;
    const float w = m.widthIncludingTrailingWhitespace + 2.0f * padX, h = m.height + 2.0f * padY;
    if (w > area.width() || h > area.height()) return;
    const float left = std::floor((area.left + area.right - w) / 2.0f), top = area.top + 8.0f;
    const RectF r{left, top, left + w, top + h};
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    D2D1_MATRIX_3X2_F saved{};
    rt_->GetTransform(&saved);
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 5.0f, 5.0f);
    brush_->SetColor(RgbToD2D(ui.bannerBg, ui.isHighContrast ? 1.0f : 0.95f));
    rt_->FillRoundedRectangle(box, brush_.Get());
    if (ui.bannerBorderWidth > 0.0f) {
        brush_->SetColor(RgbToD2D(ui.bannerBorder));
        rt_->DrawRoundedRectangle(box, brush_.Get(), ui.bannerBorderWidth);
    }
    brush_->SetColor(RgbToD2D(ui.bannerText));
    rt_->DrawTextLayout(D2D1::Point2F(r.left + padX, r.top + padY), layout.Get(), brush_.Get());
    rt_->SetTransform(saved);
    focusBannerRect_ = r;
}

void Renderer::DrawLinkHint(const RenderState& state, const RectF& area) {
    if (!state.linkHover || !(state.mouseX >= 0.0f) || !(state.mouseY >= 0.0f)) return;
    if (!uiSmallFormat_ || !dwFactory_) return;
    static const std::wstring text = L"Ctrl+Click to follow";
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), uiSmallFormat_.Get(),
                                            10000.0f, 10000.0f, layout.GetAddressOf())))
        return;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    const float padX = 8.0f, padY = 4.0f;
    const float w = m.widthIncludingTrailingWhitespace + 2.0f * padX;
    const float h = m.height + 2.0f * padY;
    // Beside the pointer, a little below and to the right; flipped to stay inside the terminal area.
    const float gap = 14.0f;
    float left = state.mouseX + gap;
    float top = state.mouseY + gap;
    if (left + w > area.right) left = state.mouseX - gap - w;
    if (top + h > area.bottom) top = state.mouseY - gap - h;
    left = std::max(area.left, std::min(left, area.right - w));
    top = std::max(area.top, std::min(top, area.bottom - h));
    const RectF r{left, top, left + w, top + h};
    const UiPalette ui = UiPaletteFor(state.settings->theme);
    D2D1_MATRIX_3X2_F saved{};
    rt_->GetTransform(&saved);
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(D2D1::RectF(r.left, r.top, r.right, r.bottom), 4.0f, 4.0f);
    brush_->SetColor(RgbToD2D(ui.bannerBg, ui.isHighContrast ? 1.0f : 0.95f));
    rt_->FillRoundedRectangle(box, brush_.Get());
    if (ui.bannerBorderWidth > 0.0f) {
        brush_->SetColor(RgbToD2D(ui.bannerBorder));
        rt_->DrawRoundedRectangle(box, brush_.Get(), ui.bannerBorderWidth);
    }
    brush_->SetColor(RgbToD2D(ui.bannerText));
    rt_->DrawTextLayout(D2D1::Point2F(r.left + padX, r.top + padY), layout.Get(), brush_.Get());
    rt_->SetTransform(saved);
}

}  // namespace tn
