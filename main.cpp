#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <d2d1_3.h>
#include <dwrite.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "webp/decode.h"
#include "KiraThorneUI.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

constexpr UINT kTimerAutoHide = 1;
constexpr UINT kTimerGif0     = 2;
constexpr UINT kTimerGif1     = 3;

namespace fs = std::filesystem;

static ID2D1Factory* pD2DFactory = nullptr;
static ID2D1HwndRenderTarget* pRenderTarget = nullptr;
static IWICImagingFactory* pWICFactory = nullptr;
static ID2D1BitmapBrush* pCheckerBrush = nullptr;
static ID2D1SolidColorBrush* pIconBrush = nullptr;
static ID2D1SolidColorBrush* pSplitLineBrush = nullptr;
static ID2D1StrokeStyle* pStrokeStyle = nullptr;

static KTUI::Context g_ui;

template <class T>
void SafeRelease(T** ppT) noexcept {
    if (ppT && *ppT) {
        (*ppT)->Release();
        *ppT = nullptr;
    }
}

struct Viewport {
    std::vector<ID2D1Bitmap*> frames;
    std::vector<UINT> delays;
    ID2D1SvgDocument* svgDoc = nullptr;
    size_t currentFrame = 0;
    bool isIconFile = false;

    float imgW = 0.0f;
    float imgH = 0.0f;
    float zoom = 1.0f;
    float panX = 0.0f;
    float panY = 0.0f;
    int rotation = 0;
    bool pixelArtMode = false;

    std::vector<fs::path> folderFiles;
    int currentIndex = -1;
    std::string fileNameUtf8;

    [[nodiscard]] ID2D1Bitmap* GetBitmap() const noexcept {
        if (frames.empty()) return nullptr;
        return frames.at(currentFrame % frames.size());
    }

    [[nodiscard]] bool HasContent() const noexcept {
        return (svgDoc != nullptr) || !frames.empty();
    }

    void Clear(HWND hwnd, UINT timerId) {
        if (hwnd) KillTimer(hwnd, timerId);
        SafeRelease(&svgDoc);
        for (auto* bmp : frames) SafeRelease(&bmp);
        frames.clear();
        delays.clear();
        currentFrame = 0;
        isIconFile = false;
        imgW = 0.0f;
        imgH = 0.0f;
        fileNameUtf8.clear();
    }
};

struct AppState {
    std::array<Viewport, 2> views;
    int activeView = 0;          // Qual painel recebe comandos do teclado (0 = Esquerda, 1 = Direita)
    bool splitScreen = false;    // Modo tela dividida 50/50
    int soloView = -1;           // -1 = normal; 0 ou 1 = painel expandido em 100% da janela

    int draggingView = -1;
    POINT lastMouse = { 0, 0 };
    DWORD lastFrameTime = 0;
    bool prevUiHovered = false;

    bool showUI = true;
    bool cursorVisible = true;
    bool isFullscreen = false;
    WINDOWPLACEMENT prevPlacement{};
} state;

[[nodiscard]] static bool IsImageExt(const fs::path& p) {
    constexpr std::array<std::wstring_view, 20> kExts = {
        L".jpg", L".jpeg", L".jpe", L".jfif",
        L".png", L".bmp", L".dib",
        L".gif", L".webp",
        L".tif", L".tiff",
        L".ico", L".cur",
        L".wdp", L".jxr",
        L".heic", L".heif", L".avif",
        L".svg"
    };
    std::wstring ext = p.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return std::find(kExts.begin(), kExts.end(), ext) != kExts.end();
}

[[nodiscard]] static D2D1_RECT_F GetViewportRect(int viewIdx, int winW, int winH) noexcept {
    if (!state.splitScreen || state.soloView == viewIdx) {
        return D2D1::RectF(0.0f, 0.0f, static_cast<float>(winW), static_cast<float>(winH));
    }
    float halfW = winW * 0.5f;
    if (viewIdx == 0) return D2D1::RectF(0.0f, 0.0f, halfW, static_cast<float>(winH));
    return D2D1::RectF(halfW, 0.0f, static_cast<float>(winW), static_cast<float>(winH));
}

static void FitToWindow(int viewIdx, HWND hwnd) {
    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    if (vp.imgW <= 0 || vp.imgH <= 0) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    D2D1_RECT_F vr = GetViewportRect(viewIdx, rc.right - rc.left, rc.bottom - rc.top);
    float viewW = vr.right - vr.left;
    float viewH = vr.bottom - vr.top;

    float w = (vp.rotation % 2 == 0) ? vp.imgW : vp.imgH;
    float h = (vp.rotation % 2 == 0) ? vp.imgH : vp.imgW;

    float scaleX = (viewW * 0.90f) / w;
    float scaleY = (viewH * 0.86f) / h;
    float maxAutoZoom = (vp.svgDoc != nullptr) ? 8.0f : 1.0f;
    vp.zoom = std::clamp(std::min(scaleX, scaleY), 0.05f, maxAutoZoom);
    vp.panX = 0.0f;
    vp.panY = 0.0f;
}

static void ApplyViewerTheme(KTUI::Theme theme) {
    g_ui.ApplyTheme(theme);
    g_ui.style.rounding = 12;
    g_ui.style.itemSpacingX = 6;

    if (pSplitLineBrush) {
        pSplitLineBrush->SetColor(g_ui.style.borderFocus.ToD2D());
    }
    if (g_ui.hwnd) {
        BOOL dark = (theme != KTUI::Theme::LightGlass) ? TRUE : FALSE;
        DwmSetWindowAttribute(g_ui.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }
}

static void CreateCheckerboardBrush() {
    SafeRelease(&pCheckerBrush);
    if (!pRenderTarget) return;

    constexpr UINT sz = 16;
    std::array<UINT32, sz * sz> pixels{};
    constexpr UINT32 c1 = 0xFF1C1F26;
    constexpr UINT32 c2 = 0xFF252932;
    for (UINT y = 0; y < sz; ++y) {
        for (UINT x = 0; x < sz; ++x) {
            bool dark = ((x / 8) + (y / 8)) % 2 == 0;
            pixels.at(y * sz + x) = dark ? c1 : c2;
        }
    }

    ID2D1Bitmap* pTile = nullptr;
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)
    );
    if (SUCCEEDED(pRenderTarget->CreateBitmap(D2D1::SizeU(sz, sz), pixels.data(), sz * 4, &props, &pTile))) {
        D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
            D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
        );
        pRenderTarget->CreateBitmapBrush(pTile, brushProps, &pCheckerBrush);
        SafeRelease(&pTile);
    }
}

static HRESULT CreateGraphicsResources(HWND hwnd) {
    if (pRenderTarget) return S_OK;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)
    );

    HRESULT hr = pD2DFactory->CreateHwndRenderTarget(
        rtProps, D2D1::HwndRenderTargetProperties(hwnd, size), &pRenderTarget
    );
    if (SUCCEEDED(hr)) {
        pRenderTarget->SetDpi(96.0f, 96.0f);
        CreateCheckerboardBrush();
        pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), &pIconBrush);
        pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.22f, 0.36f, 0.85f), &pSplitLineBrush);

        D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND
        );
        pD2DFactory->CreateStrokeStyle(strokeProps, nullptr, 0, &pStrokeStyle);

        ApplyViewerTheme(g_ui.currentTheme);
        g_ui.AttachD2DHwndTarget(hwnd, pRenderTarget);
    }
    return hr;
}

static void UpdateWindowTitle(HWND hwnd) {
    const Viewport& vp0 = state.views.at(0);
    const Viewport& vp1 = state.views.at(1);

    std::wstring title = L"Worick B. Viewer";
    if (state.splitScreen && !vp0.fileNameUtf8.empty() && !vp1.fileNameUtf8.empty()) {
        title = KTUI::Context::Utf8ToWide(vp0.fileNameUtf8 + "  |  " + vp1.fileNameUtf8) + L" - Worick B. Viewer";
    } else if (state.splitScreen && !vp1.fileNameUtf8.empty() && vp0.fileNameUtf8.empty()) {
        title = KTUI::Context::Utf8ToWide(vp1.fileNameUtf8) + L" - Worick B. Viewer";
    } else if (!vp0.fileNameUtf8.empty()) {
        title = KTUI::Context::Utf8ToWide(vp0.fileNameUtf8) + L" - Worick B. Viewer";
    }
    SetWindowTextW(hwnd, title.c_str());
}

static void SelectIconLayer(int viewIdx, int delta, HWND hwnd) {
    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    if (!vp.isIconFile || vp.frames.size() <= 1) return;

    int count = static_cast<int>(vp.frames.size());
    int next = (static_cast<int>(vp.currentFrame) + delta + count) % count;
    vp.currentFrame = static_cast<size_t>(next);

    ID2D1Bitmap* bmp = vp.GetBitmap();
    if (bmp) {
        D2D1_SIZE_F sz = bmp->GetSize();
        vp.imgW = sz.width;
        vp.imgH = sz.height;
        FitToWindow(viewIdx, hwnd);
    }
}

static void ResetAutoHideTimer(HWND hwnd) {
    if (!state.cursorVisible) {
        ShowCursor(TRUE);
        state.cursorVisible = true;
    }
    if (!state.showUI) {
        state.showUI = true;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    SetTimer(hwnd, kTimerAutoHide, 2000, nullptr);
}

static bool LoadSvgFile(Viewport& vp, const fs::path& filepath) {
    if (!pRenderTarget) return false;

    ID2D1DeviceContext5* pDC5 = nullptr;
    if (FAILED(pRenderTarget->QueryInterface(IID_PPV_ARGS(&pDC5))) || !pDC5) {
        return false;
    }

    IStream* pStream = nullptr;
    if (FAILED(SHCreateStreamOnFileW(filepath.wstring().c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, &pStream))) {
        SafeRelease(&pDC5);
        return false;
    }

    ID2D1SvgDocument* pDoc = nullptr;
    HRESULT hr = pDC5->CreateSvgDocument(pStream, D2D1::SizeF(512.0f, 512.0f), &pDoc);
    SafeRelease(&pStream);
    SafeRelease(&pDC5);

    if (FAILED(hr) || !pDoc) return false;

    ID2D1SvgElement* pRoot = nullptr;
    pDoc->GetRoot(&pRoot);

    float w = 512.0f;
    float h = 512.0f;
    if (pRoot) {
        D2D1_SVG_LENGTH widthLen{};
        D2D1_SVG_LENGTH heightLen{};
        bool hasW = SUCCEEDED(pRoot->GetAttributeValue(L"width", &widthLen)) && widthLen.value > 0.0f;
        bool hasH = SUCCEEDED(pRoot->GetAttributeValue(L"height", &heightLen)) && heightLen.value > 0.0f;

        D2D1_SVG_VIEWBOX viewBox{};
        bool hasVB = SUCCEEDED(pRoot->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &viewBox, sizeof(viewBox)));

        if (hasW && hasH) {
            w = widthLen.value;
            h = heightLen.value;
        } else if (hasVB && viewBox.width > 0.0f && viewBox.height > 0.0f) {
            w = viewBox.width;
            h = viewBox.height;
        }
        SafeRelease(&pRoot);
    }

    pDoc->SetViewportSize(D2D1::SizeF(w, h));
    vp.svgDoc = pDoc;
    vp.imgW = w;
    vp.imgH = h;
    return true;
}

[[nodiscard]] static constexpr uint32_t ReadLE24(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(*p) |
           (static_cast<uint32_t>(*(p + 1)) << 8) |
           (static_cast<uint32_t>(*(p + 2)) << 16);
}

[[nodiscard]] static constexpr uint32_t ReadLE32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(*p) |
           (static_cast<uint32_t>(*(p + 1)) << 8) |
           (static_cast<uint32_t>(*(p + 2)) << 16) |
           (static_cast<uint32_t>(*(p + 3)) << 24);
}

static bool LoadWebPFile(Viewport& vp, const fs::path& filepath) {
    FILE* f = _wfopen(filepath.wstring().c_str(), L"rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    if (sz <= 12) {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> fileBuf(static_cast<size_t>(sz));
    size_t readBytes = std::fread(fileBuf.data(), 1, fileBuf.size(), f);
    std::fclose(f);
    if (readBytes < 12) return false;

    const uint8_t* data = fileBuf.data();
    size_t size = fileBuf.size();

    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );

    if (size >= 30 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) {
        uint32_t canvasW = 0, canvasH = 0;
        bool hasAnim = false;
        size_t pos = 12;

        while (pos + 8 <= size) {
            const uint8_t* fourcc = data + pos;
            uint32_t chunkSize = ReadLE32(data + pos + 4);
            size_t payloadPos = pos + 8;
            size_t nextPos = payloadPos + chunkSize + (chunkSize & 1u);
            if (payloadPos + chunkSize > size) break;

            if (std::memcmp(fourcc, "VP8X", 4) == 0 && chunkSize >= 10) {
                uint8_t flags = *(data + payloadPos);
                hasAnim = ((flags & 0x02u) != 0);
                canvasW = ReadLE24(data + payloadPos + 4) + 1;
                canvasH = ReadLE24(data + payloadPos + 7) + 1;
            }
            pos = nextPos;
        }

        if (hasAnim && canvasW > 0 && canvasH > 0) {
            std::vector<uint8_t> canvas(static_cast<size_t>(canvasW) * canvasH * 4, 0);
            pos = 12;

            while (pos + 8 <= size) {
                const uint8_t* fourcc = data + pos;
                uint32_t chunkSize = ReadLE32(data + pos + 4);
                size_t payloadPos = pos + 8;
                size_t nextPos = payloadPos + chunkSize + (chunkSize & 1u);
                if (payloadPos + chunkSize > size) break;

                if (std::memcmp(fourcc, "ANMF", 4) == 0 && chunkSize > 16) {
                    const uint8_t* hdr = data + payloadPos;
                    uint32_t fx = ReadLE24(hdr) * 2;
                    uint32_t fy = ReadLE24(hdr + 3) * 2;
                    uint32_t fw = ReadLE24(hdr + 6) + 1;
                    uint32_t fh = ReadLE24(hdr + 9) + 1;
                    uint32_t delayMs = ReadLE24(hdr + 12);
                    if (delayMs < 16) delayMs = 100;
                    uint8_t fFlags = *(hdr + 15);
                    bool disposeBg = ((fFlags & 0x01u) != 0);
                    bool noBlend   = ((fFlags & 0x02u) != 0);

                    uint32_t subPayloadSize = chunkSize - 16;
                    std::vector<uint8_t> subWebp(12 + subPayloadSize);
                    std::memcpy(subWebp.data(), "RIFF", 4);
                    uint32_t riffLen = 4 + subPayloadSize;
                    subWebp.at(4) = static_cast<uint8_t>(riffLen & 0xFF);
                    subWebp.at(5) = static_cast<uint8_t>((riffLen >> 8) & 0xFF);
                    subWebp.at(6) = static_cast<uint8_t>((riffLen >> 16) & 0xFF);
                    subWebp.at(7) = static_cast<uint8_t>((riffLen >> 24) & 0xFF);
                    std::memcpy(subWebp.data() + 8, "WEBP", 4);
                    std::memcpy(subWebp.data() + 12, hdr + 16, subPayloadSize);

                    int decW = 0, decH = 0;
                    uint8_t* frameBgra = WebPDecodeBGRA(subWebp.data(), subWebp.size(), &decW, &decH);
                    if (frameBgra && decW > 0 && decH > 0) {
                        uint32_t copyW = std::min<uint32_t>(fw, static_cast<uint32_t>(decW));
                        uint32_t copyH = std::min<uint32_t>(fh, static_cast<uint32_t>(decH));

                        for (uint32_t row = 0; row < copyH && (fy + row) < canvasH; ++row) {
                            for (uint32_t col = 0; col < copyW && (fx + col) < canvasW; ++col) {
                                size_t srcIdx = (static_cast<size_t>(row) * decW + col) * 4;
                                size_t dstIdx = (static_cast<size_t>(fy + row) * canvasW + (fx + col)) * 4;

                                uint8_t sb = *(frameBgra + srcIdx);
                                uint8_t sg = *(frameBgra + srcIdx + 1);
                                uint8_t sr = *(frameBgra + srcIdx + 2);
                                uint8_t sa = *(frameBgra + srcIdx + 3);

                                uint8_t pb = static_cast<uint8_t>((sb * sa + 127) / 255);
                                uint8_t pg = static_cast<uint8_t>((sg * sa + 127) / 255);
                                uint8_t pr = static_cast<uint8_t>((sr * sa + 127) / 255);

                                if (noBlend || sa == 255) {
                                    canvas.at(dstIdx)     = pb;
                                    canvas.at(dstIdx + 1) = pg;
                                    canvas.at(dstIdx + 2) = pr;
                                    canvas.at(dstIdx + 3) = sa;
                                } else if (sa > 0) {
                                    uint8_t invA = 255 - sa;
                                    canvas.at(dstIdx)     = static_cast<uint8_t>(pb + (canvas.at(dstIdx) * invA + 127) / 255);
                                    canvas.at(dstIdx + 1) = static_cast<uint8_t>(pg + (canvas.at(dstIdx + 1) * invA + 127) / 255);
                                    canvas.at(dstIdx + 2) = static_cast<uint8_t>(pr + (canvas.at(dstIdx + 2) * invA + 127) / 255);
                                    canvas.at(dstIdx + 3) = static_cast<uint8_t>(sa + (canvas.at(dstIdx + 3) * invA + 127) / 255);
                                }
                            }
                        }
                        WebPFree(frameBgra);

                        ID2D1Bitmap* pFrameBmp = nullptr;
                        if (SUCCEEDED(pRenderTarget->CreateBitmap(
                                D2D1::SizeU(canvasW, canvasH), canvas.data(), canvasW * 4, &props, &pFrameBmp))) {
                            vp.frames.push_back(pFrameBmp);
                            vp.delays.push_back(delayMs);
                        }

                        if (disposeBg) {
                            for (uint32_t row = 0; row < copyH && (fy + row) < canvasH; ++row) {
                                for (uint32_t col = 0; col < copyW && (fx + col) < canvasW; ++col) {
                                    size_t dstIdx = (static_cast<size_t>(fy + row) * canvasW + (fx + col)) * 4;
                                    canvas.at(dstIdx)     = 0;
                                    canvas.at(dstIdx + 1) = 0;
                                    canvas.at(dstIdx + 2) = 0;
                                    canvas.at(dstIdx + 3) = 0;
                                }
                            }
                        }
                    }
                }
                pos = nextPos;
            }

            if (!vp.frames.empty()) return true;
        }
    }

    int w = 0, h = 0;
    uint8_t* bgra = WebPDecodeBGRA(data, size, &w, &h);
    if (bgra && w > 0 && h > 0) {
        size_t totalPixels = static_cast<size_t>(w) * h;
        for (size_t i = 0; i < totalPixels; ++i) {
            uint8_t* px = bgra + i * 4;
            uint8_t a = *(px + 3);
            if (a < 255) {
                *px       = static_cast<uint8_t>((*px * a + 127) / 255);
                *(px + 1) = static_cast<uint8_t>((*(px + 1) * a + 127) / 255);
                *(px + 2) = static_cast<uint8_t>((*(px + 2) * a + 127) / 255);
            }
        }
        ID2D1Bitmap* pWebpBmp = nullptr;
        if (SUCCEEDED(pRenderTarget->CreateBitmap(D2D1::SizeU(w, h), bgra, w * 4, &props, &pWebpBmp))) {
            vp.frames.push_back(pWebpBmp);
            vp.delays.push_back(100);
        }
        WebPFree(bgra);
    }
    return !vp.frames.empty();
}

static bool LoadImageFile(int viewIdx, const fs::path& filepath, HWND hwnd) {
    if (FAILED(CreateGraphicsResources(hwnd))) return false;

    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    UINT timerId = (viewIdx == 0) ? kTimerGif0 : kTimerGif1;
    vp.Clear(hwnd, timerId);

    std::wstring ext = filepath.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    bool isIco = (ext == L".ico" || ext == L".cur");
    bool loaded = false;

    if (ext == L".svg") {
        loaded = LoadSvgFile(vp, filepath);
    } else if (ext == L".webp") {
        loaded = LoadWebPFile(vp, filepath);
    }

    if (!loaded) {
        FILE* f = _wfopen(filepath.wstring().c_str(), L"rb");
        std::vector<uint8_t> imgBuf;
        if (f) {
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            if (sz > 0) {
                std::fseek(f, 0, SEEK_SET);
                imgBuf.resize(static_cast<size_t>(sz));
                size_t readBytes = std::fread(imgBuf.data(), 1, imgBuf.size(), f);
                imgBuf.resize(readBytes);
            }
            std::fclose(f);
        }

        IWICStream* pStream = nullptr;
        IWICBitmapDecoder* pDecoder = nullptr;
        if (!imgBuf.empty() &&
            SUCCEEDED(pWICFactory->CreateStream(&pStream)) &&
            SUCCEEDED(pStream->InitializeFromMemory(imgBuf.data(), static_cast<DWORD>(imgBuf.size()))) &&
            SUCCEEDED(pWICFactory->CreateDecoderFromStream(
                pStream, nullptr, WICDecodeMetadataCacheOnLoad, &pDecoder))) {
            UINT frameCount = 0;
            pDecoder->GetFrameCount(&frameCount);

            for (UINT i = 0; i < frameCount; ++i) {
                IWICBitmapFrameDecode* pSource = nullptr;
                IWICFormatConverter* pConverter = nullptr;
                if (SUCCEEDED(pDecoder->GetFrame(i, &pSource)) &&
                    SUCCEEDED(pWICFactory->CreateFormatConverter(&pConverter))) {
                    if (SUCCEEDED(pConverter->Initialize(
                            pSource, GUID_WICPixelFormat32bppPBGRA,
                            WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeMedianCut))) {
                        ID2D1Bitmap* pFrameBmp = nullptr;
                        if (SUCCEEDED(pRenderTarget->CreateBitmapFromWicBitmap(pConverter, nullptr, &pFrameBmp))) {
                            vp.frames.push_back(pFrameBmp);

                            UINT delayMs = 100;
                            if (!isIco) {
                                IWICMetadataQueryReader* pMeta = nullptr;
                                if (SUCCEEDED(pSource->GetMetadataQueryReader(&pMeta))) {
                                    PROPVARIANT prop;
                                    PropVariantInit(&prop);
                                    if (SUCCEEDED(pMeta->GetMetadataByName(L"/grctlext/Delay", &prop)) && prop.vt == VT_UI2) {
                                        delayMs = prop.uiVal * 10;
                                        if (delayMs < 20) delayMs = 100;
                                    }
                                    PropVariantClear(&prop);
                                    SafeRelease(&pMeta);
                                }
                            }
                            vp.delays.push_back(delayMs);
                            loaded = true;
                        }
                    }
                }
                SafeRelease(&pConverter);
                SafeRelease(&pSource);
            }
        }
        SafeRelease(&pDecoder);
        SafeRelease(&pStream);
    }

    if (loaded && isIco) {
        vp.isIconFile = true;
        std::sort(vp.frames.begin(), vp.frames.end(), [](ID2D1Bitmap* a, ID2D1Bitmap* b) {
            D2D1_SIZE_F sa = a->GetSize();
            D2D1_SIZE_F sb = b->GetSize();
            return (sa.width * sa.height) > (sb.width * sb.height);
        });
    }

    if (loaded && vp.HasContent()) {
        if (vp.svgDoc == nullptr) {
            ID2D1Bitmap* pFirst = vp.GetBitmap();
            if (pFirst) {
                D2D1_SIZE_F sz = pFirst->GetSize();
                vp.imgW = sz.width;
                vp.imgH = sz.height;
            }
        }
        vp.rotation = 0;
        vp.fileNameUtf8 = KTUI::Context::WideToUtf8(filepath.filename().wstring());
        FitToWindow(viewIdx, hwnd);
        ResetAutoHideTimer(hwnd);
        UpdateWindowTitle(hwnd);

        if (vp.svgDoc == nullptr && !vp.isIconFile && vp.frames.size() > 1) {
            SetTimer(hwnd, timerId, vp.delays.front(), nullptr);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    return false;
}

static void OpenFileAndScanFolder(int viewIdx, const fs::path& targetFile, HWND hwnd) {
    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    vp.folderFiles.clear();
    vp.currentIndex = -1;

    fs::path dir = targetFile.parent_path();
    if (dir.empty()) dir = fs::current_path();

    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file() && IsImageExt(entry.path())) {
            vp.folderFiles.push_back(entry.path());
        }
    }
    std::sort(vp.folderFiles.begin(), vp.folderFiles.end());

    for (int i = 0; i < static_cast<int>(vp.folderFiles.size()); ++i) {
        if (fs::equivalent(vp.folderFiles.at(static_cast<size_t>(i)), targetFile)) {
            vp.currentIndex = i;
            break;
        }
    }
    LoadImageFile(viewIdx, targetFile, hwnd);
}

static void OpenDialog(int viewIdx, HWND hwnd) {
    KillTimer(hwnd, kTimerAutoHide);
    if (!state.cursorVisible) {
        ShowCursor(TRUE);
        state.cursorVisible = true;
    }

    std::array<wchar_t, MAX_PATH> filename{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Imagens\0*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.bmp;*.dib;*.gif;*.webp;*.tif;*.tiff;*.ico;*.cur;*.wdp;*.jxr;*.heic;*.heif;*.avif;*.svg\0Todos\0*.*\0";
    ofn.lpstrFile = filename.data();
    ofn.nMaxFile = static_cast<DWORD>(filename.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        OpenFileAndScanFolder(viewIdx, fs::path(filename.data()), hwnd);
    }
}

static void ApplyZoomStep(int viewIdx, bool zoomIn, float step) {
    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    if (!vp.HasContent()) return;

    float snapped = std::round(vp.zoom / step) * step;
    if (zoomIn) {
        vp.zoom = (snapped > vp.zoom + 0.002f) ? snapped : (snapped + step);
    } else {
        vp.zoom = (snapped < vp.zoom - 0.002f) ? snapped : (snapped - step);
    }
    vp.zoom = std::clamp(vp.zoom, 0.05f, 64.0f);
}

static void DrawVectorIcon(ID2D1HwndRenderTarget* rt, ID2D1SolidColorBrush* brush, ID2D1StrokeStyle* strokeStyle, int idx, D2D1_RECT_F r) {
    float cx = (r.left + r.right) * 0.5f;
    float cy = (r.top + r.bottom) * 0.5f;
    float s = 1.8f;

    if (idx == 0) { // Abrir (Pasta)
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 8, cy - 3, cx + 8, cy + 6), 1.5f, 1.5f), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - 8, cy - 3), D2D1::Point2F(cx - 4, cy - 6), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - 4, cy - 6), D2D1::Point2F(cx + 1, cy - 6), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + 1, cy - 6), D2D1::Point2F(cx + 3, cy - 3), brush, s, strokeStyle);
    } else if (idx == 1 || idx == 2) { // Lupa + / -
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2, cy - 2), 5.5f, 5.5f), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + 2, cy + 2), D2D1::Point2F(cx + 7, cy + 7), brush, s + 0.3f, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - 4.5f, cy - 2), D2D1::Point2F(cx + 0.5f, cy - 2), brush, 1.5f, strokeStyle);
        if (idx == 1) rt->DrawLine(D2D1::Point2F(cx - 2, cy - 4.5f), D2D1::Point2F(cx - 2, cy + 0.5f), brush, 1.5f, strokeStyle);
    } else if (idx == 3) { // Ajustar a tela
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 7, cy - 5.5f, cx + 7, cy + 5.5f), 1.5f, 1.5f), brush, s, strokeStyle);
        rt->DrawRectangle(D2D1::RectF(cx - 3.5f, cy - 2.5f, cx + 3.5f, cy + 2.5f), brush, 1.3f, strokeStyle);
    } else if (idx == 4) { // Anterior (<)
        rt->DrawLine(D2D1::Point2F(cx + 3, cy - 6.5f), D2D1::Point2F(cx - 3.5f, cy), brush, 2.2f, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - 3.5f, cy), D2D1::Point2F(cx + 3, cy + 6.5f), brush, 2.2f, strokeStyle);
    } else if (idx == 5) { // Proxima (>)
        rt->DrawLine(D2D1::Point2F(cx - 3, cy - 6.5f), D2D1::Point2F(cx + 3, cy), brush, 2.2f, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + 3, cy), D2D1::Point2F(cx - 3, cy + 6.5f), brush, 2.2f, strokeStyle);
    } else if (idx == 6 || idx == 7) { // Girar Esquerda (6) / Girar Direita (7)
        ID2D1PathGeometry* pGeo = nullptr;
        float rArc = 6.0f;
        if (SUCCEEDED(pD2DFactory->CreatePathGeometry(&pGeo))) {
            ID2D1GeometrySink* pSink = nullptr;
            if (SUCCEEDED(pGeo->Open(&pSink))) {
                if (idx == 6) {
                    pSink->BeginFigure(D2D1::Point2F(cx, cy + rArc), D2D1_FIGURE_BEGIN_HOLLOW);
                    pSink->AddArc(D2D1::ArcSegment(
                        D2D1::Point2F(cx - rArc, cy), D2D1::SizeF(rArc, rArc), 0.0f,
                        D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE
                    ));
                } else {
                    pSink->BeginFigure(D2D1::Point2F(cx, cy + rArc), D2D1_FIGURE_BEGIN_HOLLOW);
                    pSink->AddArc(D2D1::ArcSegment(
                        D2D1::Point2F(cx + rArc, cy), D2D1::SizeF(rArc, rArc), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE
                    ));
                }
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);
                pSink->Close();
                SafeRelease(&pSink);
                rt->DrawGeometry(pGeo, brush, s, strokeStyle);
            }
            SafeRelease(&pGeo);
        }

        if (idx == 6) {
            float tx = cx - rArc, ty = cy;
            rt->DrawLine(D2D1::Point2F(tx, ty), D2D1::Point2F(tx - 2.6f, ty - 3.2f), brush, s, strokeStyle);
            rt->DrawLine(D2D1::Point2F(tx, ty), D2D1::Point2F(tx + 3.2f, ty - 2.6f), brush, s, strokeStyle);
        } else {
            float tx = cx + rArc, ty = cy;
            rt->DrawLine(D2D1::Point2F(tx, ty), D2D1::Point2F(tx + 2.6f, ty - 3.2f), brush, s, strokeStyle);
            rt->DrawLine(D2D1::Point2F(tx, ty), D2D1::Point2F(tx - 3.2f, ty - 2.6f), brush, s, strokeStyle);
        }
    } else if (idx == 8) { // Tela Cheia / Expandir
        float d = 6.5f, l = 3.5f;
        rt->DrawLine(D2D1::Point2F(cx - d, cy - d + l), D2D1::Point2F(cx - d, cy - d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx - d + l, cy - d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + d - l, cy - d), D2D1::Point2F(cx + d, cy - d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx + d, cy - d + l), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - d, cy + d - l), D2D1::Point2F(cx - d, cy + d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx - d, cy + d), D2D1::Point2F(cx - d + l, cy + d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + d - l, cy + d), D2D1::Point2F(cx + d, cy + d), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx + d, cy + d), D2D1::Point2F(cx + d, cy + d - l), brush, s, strokeStyle);
    } else if (idx == 9) { // Tela Dividida ( | )
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 7.5f, cy - 5.5f, cx + 7.5f, cy + 5.5f), 1.5f, 1.5f), brush, s, strokeStyle);
        rt->DrawLine(D2D1::Point2F(cx, cy - 5.5f), D2D1::Point2F(cx, cy + 5.5f), brush, s, strokeStyle);
    } else if (idx == 10) { // Trocar Tema (Paleta/Circulo)
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 6.2f, 6.2f), brush, s, strokeStyle);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.3f, cy - 1.5f), 1.3f, 1.3f), brush);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 2.3f, cy - 1.5f), 1.3f, 1.3f), brush);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 2.6f), 1.3f, 1.3f), brush);
    } else if (idx == 11) { // Modo Pixel Art (Grade 2x2)
        rt->DrawRectangle(D2D1::RectF(cx - 5.5f, cy - 5.5f, cx - 0.5f, cy - 0.5f), brush, 1.5f, strokeStyle);
        rt->DrawRectangle(D2D1::RectF(cx + 0.5f, cy - 5.5f, cx + 5.5f, cy - 0.5f), brush, 1.5f, strokeStyle);
        rt->DrawRectangle(D2D1::RectF(cx - 5.5f, cy + 0.5f, cx - 0.5f, cy + 5.5f), brush, 1.5f, strokeStyle);
        rt->FillRectangle(D2D1::RectF(cx + 0.5f, cy + 0.5f, cx + 5.5f, cy + 5.5f), brush);
    }
}

static void ToggleFullscreen(HWND hwnd) {
    DWORD style = GetWindowLong(hwnd, GWL_STYLE);
    if (!state.isFullscreen) {
        state.prevPlacement.length = sizeof(state.prevPlacement);
        GetWindowPlacement(hwnd, &state.prevPlacement);
        SetWindowLong(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        state.isFullscreen = true;
    } else {
        SetWindowLong(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd, &state.prevPlacement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        state.isFullscreen = false;
    }
}

static void DrawViewportImage(int viewIdx, D2D1_RECT_F vr) {
    const Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    if (!vp.HasContent()) return;

    float viewW = vr.right - vr.left;
    float viewH = vr.bottom - vr.top;
    float cx = vr.left + viewW * 0.5f + vp.panX;
    float cy = vr.top + viewH * 0.5f + vp.panY;

    pRenderTarget->PushAxisAlignedClip(vr, D2D1_ANTIALIAS_MODE_ALIASED);

    D2D1::Matrix3x2F transform =
        D2D1::Matrix3x2F::Translation(-vp.imgW * 0.5f, -vp.imgH * 0.5f) *
        D2D1::Matrix3x2F::Rotation(vp.rotation * 90.0f) *
        D2D1::Matrix3x2F::Scale(vp.zoom, vp.zoom) *
        D2D1::Matrix3x2F::Translation(cx, cy);

    pRenderTarget->SetTransform(transform);
    D2D1_RECT_F imgRect = D2D1::RectF(0, 0, vp.imgW, vp.imgH);

    if (pCheckerBrush) pRenderTarget->FillRectangle(imgRect, pCheckerBrush);

    if (vp.svgDoc != nullptr) {
        ID2D1DeviceContext5* pDC5 = nullptr;
        if (SUCCEEDED(pRenderTarget->QueryInterface(IID_PPV_ARGS(&pDC5))) && pDC5) {
            pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pDC5->DrawSvgDocument(vp.svgDoc);
            pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            SafeRelease(&pDC5);
        }
    } else if (ID2D1Bitmap* pBitmap = vp.GetBitmap()) {
        bool useNearest = vp.pixelArtMode || (state.draggingView == viewIdx);
        D2D1_BITMAP_INTERPOLATION_MODE interp = useNearest
            ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
            : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;

        pRenderTarget->DrawBitmap(pBitmap, imgRect, 1.0f, interp);
    }

    pRenderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
    pRenderTarget->PopAxisAlignedClip();
}

static void DrawViewportHUD(int viewIdx, D2D1_RECT_F vr, HWND hwnd) {
    Viewport& vp = state.views.at(static_cast<size_t>(viewIdx));
    bool hasContent = vp.HasContent();
    float scale = g_ui.dpiScale;
    float viewW = vr.right - vr.left;
    bool isLight = (g_ui.currentTheme == KTUI::Theme::LightGlass);

    g_ui.PushID(viewIdx);

    int badgeX = static_cast<int>(vr.left + 14 * scale);
    int badgeY = static_cast<int>(vr.top + 14 * scale);
    if (hasContent) {
        std::string infoStr = std::to_string(static_cast<int>(vp.imgW)) + " x " + std::to_string(static_cast<int>(vp.imgH)) +
                              "  •  " + std::to_string(static_cast<int>(vp.zoom * 100.0f + 0.5f)) + "%";
        if (vp.svgDoc != nullptr) {
            infoStr += "  •  SVG";
        }
        if (state.splitScreen && state.activeView == viewIdx) {
            infoStr = "● " + infoStr;
        }
        KTUI::Color badgeAccent = isLight
            ? g_ui.style.borderFocus
            : ((state.splitScreen && state.activeView == viewIdx) ? g_ui.style.borderFocus : g_ui.style.accent);
        g_ui.SetCursorPos(badgeX, badgeY).Badge(infoStr, badgeAccent);
    } else if (state.splitScreen) {
        KTUI::Color emptyCol = isLight ? g_ui.style.text : KTUI::Color(170, 175, 190);
        g_ui.SetCursorPos(badgeX, badgeY)
            .Badge(viewIdx == 0 ? "Lado Esquerdo • Arraste ou Abra uma Imagem" : "Lado Direito • Arraste ou Abra uma Imagem", emptyCol);
    }

    int btnW = 34;
    int navW = 42;
    int btnH = 34;
    int btnCount = 12;
    bool hasIcoLayers = (vp.isIconFile && vp.frames.size() > 1);

    auto calcTotalLogicalW = [&](int bW, int nW) -> int {
        int w = (bW * 10) + (nW * 2) + (6 * (btnCount - 1)) + 24;
        if (hasIcoLayers) w += (24 * 2) + 58 + (6 * 3);
        return w;
    };

    int totalLogicalW = calcTotalLogicalW(btnW, navW);
    int maxAvailLogicalW = std::max(280, static_cast<int>((viewW - 24.0f * scale) / scale));
    if (totalLogicalW > maxAvailLogicalW) {
        float ratio = static_cast<float>(maxAvailLogicalW) / static_cast<float>(totalLogicalW);
        btnW = std::max(22, static_cast<int>(std::floor(btnW * ratio)));
        navW = std::max(26, static_cast<int>(std::floor(navW * ratio)));
        totalLogicalW = calcTotalLogicalW(btnW, navW);
    }

    int barW = static_cast<int>(totalLogicalW * scale);
    int barH = static_cast<int>(58 * scale);
    int barX = static_cast<int>(vr.left + std::max(8.0f * scale, (viewW - barW) * 0.5f));
    int barY = static_cast<int>(vr.bottom - barH - 16 * scale);

    g_ui.SetCursorPos(barX, barY);
    if (auto bar = g_ui.Panel("", g_ui.style.accent, totalLogicalW)) {
        auto drawBtn = [&](int iconIdx, int w, int h, const char* tip, bool activeHighlight = false) -> bool {
            KTUI::Color bg = activeHighlight ? g_ui.style.toggleActive : KTUI::Color(0, 0, 0, 0);
            bool clicked = g_ui.IconButton(w, h, [=](int bx, int by, int bw, int bh) {
                if (pIconBrush && pStrokeStyle) {
                    D2D1_RECT_F r = D2D1::RectF(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(bx + bw), static_cast<float>(by + bh));
                    DrawVectorIcon(pRenderTarget, pIconBrush, pStrokeStyle, iconIdx, r);
                }
            }, bg);
            g_ui.Tooltip(tip);
            return clicked;
        };

        if (drawBtn(0, btnW, btnH, "Abrir Imagem")) {
            state.activeView = viewIdx;
            PostMessageW(hwnd, WM_APP + 2, static_cast<WPARAM>(viewIdx), 0);
        }
        g_ui.SameLine();
        if (drawBtn(1, btnW, btnH, "Aumentar Zoom (+25%)") && hasContent) {
            state.activeView = viewIdx;
            ApplyZoomStep(viewIdx, true, 0.25f);
        }
        g_ui.SameLine();
        if (drawBtn(2, btnW, btnH, "Diminuir Zoom (-25%)") && hasContent) {
            state.activeView = viewIdx;
            ApplyZoomStep(viewIdx, false, 0.25f);
        }
        g_ui.SameLine();
        if (drawBtn(3, btnW, btnH, "Ajustar a Tela (Espaco)") && hasContent) {
            state.activeView = viewIdx;
            FitToWindow(viewIdx, hwnd);
        }
        g_ui.SameLine();
        if (drawBtn(4, navW, btnH, "Anterior (Seta Esquerda)", true) && !vp.folderFiles.empty()) {
            state.activeView = viewIdx;
            vp.currentIndex = (vp.currentIndex - 1 + static_cast<int>(vp.folderFiles.size())) % static_cast<int>(vp.folderFiles.size());
            LoadImageFile(viewIdx, vp.folderFiles.at(static_cast<size_t>(vp.currentIndex)), hwnd);
        }
        g_ui.SameLine();
        if (drawBtn(5, navW, btnH, "Proxima (Seta Direita)", true) && !vp.folderFiles.empty()) {
            state.activeView = viewIdx;
            vp.currentIndex = (vp.currentIndex + 1) % static_cast<int>(vp.folderFiles.size());
            LoadImageFile(viewIdx, vp.folderFiles.at(static_cast<size_t>(vp.currentIndex)), hwnd);
        }

        g_ui.SameLine();
        if (drawBtn(6, btnW, btnH, "Girar Esquerda") && hasContent) {
            state.activeView = viewIdx;
            vp.rotation = (vp.rotation + 3) % 4;
        }
        g_ui.SameLine();
        if (drawBtn(7, btnW, btnH, "Girar Direita") && hasContent) {
            state.activeView = viewIdx;
            vp.rotation = (vp.rotation + 1) % 4;
        }

        if (hasIcoLayers) {
            g_ui.SameLine();
            if (drawBtn(4, 24, btnH, "Tamanho Maior do Icone")) {
                state.activeView = viewIdx;
                SelectIconLayer(viewIdx, -1, hwnd);
            }
            g_ui.SameLine();
            std::string layerTxt = std::to_string(vp.currentFrame + 1) + "/" + std::to_string(vp.frames.size());
            g_ui.AlignText().Text(layerTxt, true);
            g_ui.Tooltip("Camada de Resolucao do Icone (.ico/.cur)");
            g_ui.SameLine();
            if (drawBtn(5, 24, btnH, "Tamanho Menor do Icone")) {
                state.activeView = viewIdx;
                SelectIconLayer(viewIdx, +1, hwnd);
            }
        }

        g_ui.SameLine();
        if (drawBtn(11, btnW, btnH, vp.pixelArtMode ? "Filtro: Pixel Art (Nitido)" : "Filtro: Suave (Linear)", vp.pixelArtMode)) {
            state.activeView = viewIdx;
            vp.pixelArtMode = !vp.pixelArtMode;
            g_ui.Toast(vp.pixelArtMode ? "Filtro: Pixel Art (Nitido)" : "Filtro: Suave (Linear)");
        }

        g_ui.SameLine();
        bool splitHighlight = state.splitScreen;
        if (drawBtn(9, btnW, btnH, "Tela Dividida (2 Paineis)", splitHighlight)) {
            state.splitScreen = !state.splitScreen;
            state.soloView = -1;
            if (!state.splitScreen) state.activeView = 0;
            FitToWindow(0, hwnd);
            if (state.splitScreen) FitToWindow(1, hwnd);
        }

        g_ui.SameLine();
        if (drawBtn(10, btnW, btnH, "Trocar Tema")) {
            g_ui.CycleTheme();
            ApplyViewerTheme(g_ui.currentTheme);
            std::string msg = "Tema: ";
            msg.append(g_ui.GetCurrentThemeName());
            g_ui.Toast(msg);
        }

        g_ui.SameLine();
        bool soloActive = (state.splitScreen && state.soloView == viewIdx);
        const char* expandTip = state.splitScreen
            ? (soloActive ? "Restaurar Tela Dividida" : "Expandir Este Painel")
            : "Tela Cheia (F11)";
        if (drawBtn(8, btnW, btnH, expandTip, soloActive)) {
            state.activeView = viewIdx;
            if (state.splitScreen) {
                state.soloView = soloActive ? -1 : viewIdx;
                FitToWindow(0, hwnd);
                FitToWindow(1, hwnd);
            } else {
                PostMessageW(hwnd, WM_APP + 1, 0, 0);
            }
        }
    }

    g_ui.PopID();
}

static void OnPaint(HWND hwnd) {
    if (FAILED(CreateGraphicsResources(hwnd))) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    if (winW <= 0 || winH <= 0) return;

    pRenderTarget->BeginDraw();
    pRenderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
    pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    pRenderTarget->Clear(D2D1::ColorF(0.07f, 0.08f, 0.10f));

    if (!state.splitScreen) {
        DrawViewportImage(0, GetViewportRect(0, winW, winH));
    } else if (state.soloView != -1) {
        DrawViewportImage(state.soloView, GetViewportRect(state.soloView, winW, winH));
    } else {
        D2D1_RECT_F r0 = GetViewportRect(0, winW, winH);
        D2D1_RECT_F r1 = GetViewportRect(1, winW, winH);
        DrawViewportImage(0, r0);
        DrawViewportImage(1, r1);

        if (pSplitLineBrush) {
            float midX = winW * 0.5f;
            pRenderTarget->DrawLine(D2D1::Point2F(midX, 0.0f), D2D1::Point2F(midX, static_cast<float>(winH)), pSplitLineBrush, 2.0f);
        }
    }

    if (state.showUI) {
        pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        g_ui.BeginHUDFrame(winW, winH);

        if (!state.splitScreen) {
            DrawViewportHUD(0, GetViewportRect(0, winW, winH), hwnd);
        } else if (state.soloView != -1) {
            DrawViewportHUD(state.soloView, GetViewportRect(state.soloView, winW, winH), hwnd);
        } else {
            DrawViewportHUD(0, GetViewportRect(0, winW, winH), hwnd);
            DrawViewportHUD(1, GetViewportRect(1, winW, winH), hwnd);
        }

        g_ui.EndHUDFrame();
    }

    if (pRenderTarget->EndDraw() == D2DERR_RECREATE_TARGET) {
        g_ui.ReleaseD2DHwndTarget();
        state.views.at(0).Clear(hwnd, kTimerGif0);
        state.views.at(1).Clear(hwnd, kTimerGif1);
        SafeRelease(&pCheckerBrush);
        SafeRelease(&pIconBrush);
        SafeRelease(&pSplitLineBrush);
        SafeRelease(&pStrokeStyle);
        SafeRelease(&pRenderTarget);
    }
}

[[nodiscard]] static int GetViewAtPoint(HWND hwnd, int x) noexcept {
    if (!state.splitScreen) return 0;
    if (state.soloView != -1) return state.soloView;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int winW = rc.right - rc.left;
    return (x >= winW / 2) ? 1 : 0;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool uiCaptured = g_ui.HandleExternalMessage(msg, wParam, lParam);
    bool hasAnyContent = state.views.at(0).HasContent() || state.views.at(1).HasContent();

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_APP + 1:
            ToggleFullscreen(hwnd);
            return 0;

        case WM_APP + 2:
            OpenDialog(static_cast<int>(wParam), hwnd);
            return 0;

        case WM_TIMER: {
            if (wParam == kTimerAutoHide && state.draggingView == -1 && !g_ui.IsAnyItemHovered() && hasAnyContent && GetActiveWindow() == hwnd) {
                KillTimer(hwnd, kTimerAutoHide);
                state.showUI = false;
                if (state.cursorVisible) {
                    ShowCursor(FALSE);
                    state.cursorVisible = false;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wParam == kTimerGif0 || wParam == kTimerGif1) {
                int vIdx = (wParam == kTimerGif0) ? 0 : 1;
                Viewport& vp = state.views.at(static_cast<size_t>(vIdx));
                if (!vp.isIconFile && vp.frames.size() > 1) {
                    vp.currentFrame = (vp.currentFrame + 1) % vp.frames.size();
                    SetTimer(hwnd, wParam, vp.delays.at(vp.currentFrame), nullptr);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_NCMOUSEMOVE:
        case WM_KILLFOCUS: {
            if (!state.cursorVisible) {
                ShowCursor(TRUE);
                state.cursorVisible = true;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wParam);
            POINT dropPt = { 0, 0 };
            DragQueryPoint(hDrop, &dropPt);
            int targetView = GetViewAtPoint(hwnd, dropPt.x);

            UINT len = DragQueryFileW(hDrop, 0, nullptr, 0);
            if (len > 0) {
                std::wstring droppedPath(len + 1, L'\0');
                if (DragQueryFileW(hDrop, 0, droppedPath.data(), len + 1) > 0) {
                    droppedPath.resize(len);
                    fs::path p(droppedPath);
                    if (fs::is_regular_file(p) && IsImageExt(p)) {
                        state.activeView = targetView;
                        OpenFileAndScanFolder(targetView, p, hwnd);
                    }
                }
            }
            DragFinish(hDrop);
            return 0;
        }
        case WM_PAINT: {
            OnPaint(hwnd);
            ValidateRect(hwnd, nullptr);
            return 0;
        }
        case WM_SIZE: {
            if (pRenderTarget && wParam != SIZE_MINIMIZED) {
                pRenderTarget->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            ResetAutoHideTimer(hwnd);
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &pt);
            int targetView = GetViewAtPoint(hwnd, pt.x);
            if (state.views.at(static_cast<size_t>(targetView)).HasContent()) {
                state.activeView = targetView;
                short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                float step = ctrlDown ? 2.50f : 0.05f;
                ApplyZoomStep(targetView, delta > 0, step);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            ResetAutoHideTimer(hwnd);
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            int targetView = GetViewAtPoint(hwnd, pt.x);
            state.activeView = targetView;
            InvalidateRect(hwnd, nullptr, FALSE);

            if (!uiCaptured && state.views.at(static_cast<size_t>(targetView)).HasContent()) {
                state.draggingView = targetView;
                state.lastMouse = pt;
                SetCapture(hwnd);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            ResetAutoHideTimer(hwnd);
            bool curUiHovered = uiCaptured || g_ui.IsAnyItemHovered();
            if (curUiHovered || state.prevUiHovered) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            state.prevUiHovered = curUiHovered;
            if (state.draggingView != -1) {
                POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
                Viewport& vp = state.views.at(static_cast<size_t>(state.draggingView));
                vp.panX += static_cast<float>(pt.x - state.lastMouse.x);
                vp.panY += static_cast<float>(pt.y - state.lastMouse.y);
                state.lastMouse = pt;

                DWORD now = GetTickCount();
                if (now - state.lastFrameTime >= 16) {
                    state.lastFrameTime = now;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (uiCaptured) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (state.draggingView != -1) {
                state.draggingView = -1;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            int vIdx = state.activeView;
            Viewport& vp = state.views.at(static_cast<size_t>(vIdx));

            if (wParam == VK_LEFT && !vp.folderFiles.empty()) {
                vp.currentIndex = (vp.currentIndex - 1 + static_cast<int>(vp.folderFiles.size())) % static_cast<int>(vp.folderFiles.size());
                LoadImageFile(vIdx, vp.folderFiles.at(static_cast<size_t>(vp.currentIndex)), hwnd);
            } else if (wParam == VK_RIGHT && !vp.folderFiles.empty()) {
                vp.currentIndex = (vp.currentIndex + 1) % static_cast<int>(vp.folderFiles.size());
                LoadImageFile(vIdx, vp.folderFiles.at(static_cast<size_t>(vp.currentIndex)), hwnd);
            } else if (wParam == VK_F11) {
                ToggleFullscreen(hwnd);
            } else if (wParam == VK_SPACE || wParam == '0') {
                FitToWindow(vIdx, hwnd);
                ResetAutoHideTimer(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wParam == VK_ESCAPE) {
                if (state.soloView != -1) {
                    state.soloView = -1;
                    FitToWindow(0, hwnd);
                    FitToWindow(1, hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (state.isFullscreen) {
                    ToggleFullscreen(hwnd);
                } else {
                    PostQuitMessage(0);
                }
            }
            return 0;
        }
        case WM_DESTROY: {
            if (!state.cursorVisible) {
                ShowCursor(TRUE);
                state.cursorVisible = true;
            }
            g_ui.ReleaseD2DHwndTarget();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int main() {
    HINSTANCE hInstance = GetModuleHandleW(nullptr);
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    g_ui.ApplyTheme(KTUI::Theme::SilverFang);
    g_ui.EnableThemePersistence(L"Worick B. Viewer");
    ApplyViewerTheme(g_ui.currentTheme);

    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &pD2DFactory);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWICFactory));

    HICON hIconBig = reinterpret_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    HICON hIconSmall = reinterpret_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = hIconBig;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"D2DViewerClass";
    wc.hIconSm = hIconSmall;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Worick B. Viewer", WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT, 1024, 720, nullptr, nullptr, hInstance, nullptr);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSmall));

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    DragAcceptFiles(hwnd, TRUE);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc > 1 && fs::exists(*(argv + 1))) {
            OpenFileAndScanFolder(0, fs::path(*(argv + 1)), hwnd);
        }
        LocalFree(argv);
    }

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    state.views.at(0).Clear(nullptr, 0);
    state.views.at(1).Clear(nullptr, 0);
    SafeRelease(&pCheckerBrush);
    SafeRelease(&pIconBrush);
    SafeRelease(&pSplitLineBrush);
    SafeRelease(&pStrokeStyle);
    SafeRelease(&pWICFactory);
    SafeRelease(&pRenderTarget);
    SafeRelease(&pD2DFactory);
    CoUninitialize();
    return 0;
}
