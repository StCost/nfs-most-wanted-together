#include <intrin.h>
#include "overlay.h"
#include "log.h"
#include "mem.h"
#include "config.h"
#include "input.h"
#include "together.h"
#include "game.h"
#include "tickutil.h"
#include <cstdint>
#include <algorithm>
#include <cmath>

// speed.exe v1.3: import address table slot for d3d9!Direct3DCreate9
static constexpr uintptr_t IAT_Direct3DCreate9 = 0x8904A8;

namespace {
    using Direct3DCreate9_t = IDirect3D9* (WINAPI*)(UINT);
    using CreateDevice_t    = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
    using Present_t         = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
    using Reset_t           = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);

    Direct3DCreate9_t o_Direct3DCreate9 = nullptr;
    CreateDevice_t    o_CreateDevice = nullptr;
    Present_t         o_Present = nullptr;
    uint32_t          g_frames = 0;
    Reset_t           o_Reset = nullptr;

    IDirect3DDevice9* g_dev = nullptr;
    Overlay::FrameCallback g_cb = nullptr;

    // ---- text rendering (GDI -> managed texture) ----
    constexpr int TEX_W = 1024, TEX_H = 256;
    IDirect3DTexture9* g_tex = nullptr;
    std::string g_text, g_texText;
    int  g_textW = 0, g_textH = 0;
    bool g_visible = true;
    std::string g_shotPath;
    bool g_shotOverlay = false;   // test command "shot+": the frame as shown, with our overlay / page     // test command: save the next frame (without our overlay) as a BMP

    void SaveBackBuffer(IDirect3DDevice9* dev, const std::string& path) {
        IDirect3DSurface9* bb = nullptr; IDirect3DSurface9* sys = nullptr;
        if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
        D3DSURFACE_DESC d; bb->GetDesc(&d);
        IDirect3DSurface9* src = bb; IDirect3DSurface9* rt = nullptr;
        if (d.MultiSampleType != D3DMULTISAMPLE_NONE) {   // resolve first
            if (SUCCEEDED(dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr))) {
                dev->StretchRect(bb, nullptr, rt, nullptr, D3DTEXF_NONE); src = rt;
            }
        }
        if (SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
            SUCCEEDED(dev->GetRenderTargetData(src, sys))) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
                if (FILE* f = fopen(path.c_str(), "wb")) {   // 32-bit BMP, top-down (X8R8G8B8 / A8R8G8B8)
                    BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
                    ih.biSize = sizeof(ih); ih.biWidth = d.Width; ih.biHeight = -(LONG)d.Height; ih.biPlanes = 1; ih.biBitCount = 32;
                    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + d.Width * d.Height * 4;
                    fwrite(&fh, sizeof(fh), 1, f); fwrite(&ih, sizeof(ih), 1, f);
                    for (UINT y = 0; y < d.Height; ++y) fwrite((uint8_t*)lr.pBits + y * lr.Pitch, 4, d.Width, f);
                    fclose(f);
                    LOG("Screenshot saved: %s (%ux%u)", path.c_str(), d.Width, d.Height);
                }
                sys->UnlockRect();
            }
        }
        if (sys) sys->Release();
        if (rt) rt->Release();
        bb->Release();
    }   // a notification is up: draw even when the overlay is hidden (F8)
    // Initialised at DLL load (static constructor), before anything can call SetText.
    struct TextLock {
        CRITICAL_SECTION cs;
        TextLock() { InitializeCriticalSection(&cs); }
    } g_textLock;
    #define g_textCs (g_textLock.cs)

    bool RebuildTexture(IDirect3DDevice9* dev) {
        if (!g_tex) {
            if (FAILED(dev->CreateTexture(TEX_W, TEX_H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex, nullptr))) {
                g_tex = nullptr;
                return false;
            }
        }

        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = TEX_W;
        bi.bmiHeader.biHeight = -TEX_H; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (!bmp || !bits) {   // out of GDI handles / memory: skip this update instead of writing to null
            if (bmp) DeleteObject(bmp);
            if (dc) DeleteDC(dc);
            return false;
        }
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        HFONT font = CreateFontA(18, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Consolas");
        HGDIOBJ oldFont = SelectObject(dc, font);

        memset(bits, 0, TEX_W * TEX_H * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT rc{ 6, 4, TEX_W - 6, TEX_H - 4 };
        DrawTextA(dc, g_texText.c_str(), -1, &rc, DT_LEFT | DT_TOP | DT_NOPREFIX);
        RECT calc{ 0, 0, TEX_W - 12, TEX_H - 8 };
        DrawTextA(dc, g_texText.c_str(), -1, &calc, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_CALCRECT);
        g_textW = (std::min)((int)calc.right + 12, TEX_W);
        g_textH = (std::min)((int)calc.bottom + 8, TEX_H);
        GdiFlush();

        D3DLOCKED_RECT lr;
        if (SUCCEEDED(g_tex->LockRect(0, &lr, nullptr, 0))) {
            const uint32_t* src = (const uint32_t*)bits;
            for (int y = 0; y < TEX_H; ++y) {
                uint32_t* dst = (uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch);
                for (int x = 0; x < TEX_W; ++x) {
                    uint32_t c = src[y * TEX_W + x] & 0xFF; // white text, use one channel as alpha
                    dst[x] = (c << 24) | 0x00FFFFFF;
                }
            }
            g_tex->UnlockRect(0);
        }

        SelectObject(dc, oldFont);
        SelectObject(dc, oldBmp);
        DeleteObject(font);
        DeleteObject(bmp);
        DeleteDC(dc);
        return true;
    }

    struct Vtx { float x, y, z, rhw; DWORD color; float u, v; };

    // Fixed-function states for drawing pre-transformed, textured quads on top of the frame.
    void SetupStates(IDirect3DDevice9* dev) {
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    }

    void DrawOverlay(IDirect3DDevice9* dev) {
        std::string text;
        EnterCriticalSection(&g_textCs);
        text = g_text;
        LeaveCriticalSection(&g_textCs);
        if (text.empty()) return;

        if (!g_tex || text != g_texText) {
            g_texText = text;
            if (!RebuildTexture(dev)) return;
        }


        SetupStates(dev);

        const float x0 = 10.f, y0 = 10.f;
        const float w = (float)g_textW, h = (float)g_textH;
        const float u1 = w / TEX_W, v1 = h / TEX_H;

        // background panel (texture disabled -> diffuse only)
        dev->SetTexture(0, nullptr);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
        const DWORD bg = 0xA0000000;
        Vtx quad[4] = {
            { x0 - .5f,     y0 - .5f,     0, 1, bg, 0, 0 },
            { x0 + w - .5f, y0 - .5f,     0, 1, bg, 0, 0 },
            { x0 - .5f,     y0 + h - .5f, 0, 1, bg, 0, 0 },
            { x0 + w - .5f, y0 + h - .5f, 0, 1, bg, 0, 0 },
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vtx));

        // text
        dev->SetTexture(0, g_tex);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        const DWORD fg = 0xFFFFFFFF;
        Vtx tq[4] = {
            { x0 - .5f,     y0 - .5f,     0, 1, fg, 0,  0  },
            { x0 + w - .5f, y0 - .5f,     0, 1, fg, u1, 0  },
            { x0 - .5f,     y0 + h - .5f, 0, 1, fg, 0,  v1 },
            { x0 + w - .5f, y0 + h - .5f, 0, 1, fg, u1, v1 },
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, tq, sizeof(Vtx));

    }


    // ---- the Together settings page (together.cpp paints it, we put it on screen) ----
    constexpr int TG_W = 1024, TG_H = 1024;
    IDirect3DTexture9* g_tgTex = nullptr;
    int g_tgW = 0, g_tgH = 0;

    void DrawTogether(IDirect3DDevice9* dev, UINT bbW, UINT bbH) {
        if (!Together::Visible()) return;
        if (!g_tgTex) {
            if (FAILED(dev->CreateTexture(TG_W, TG_H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tgTex, nullptr))) { g_tgTex = nullptr; return; }
            g_tgW = g_tgH = 0;
        }
        if (Together::Dirty() || !g_tgW) {
            D3DLOCKED_RECT lr;
            if (FAILED(g_tgTex->LockRect(0, &lr, nullptr, 0))) return;
            int w = 0, h = 0;
            if (!Together::Paint((uint32_t*)lr.pBits, lr.Pitch / 4, TG_W, TG_H, &w, &h)) w = h = 0;
            g_tgTex->UnlockRect(0);
            g_tgW = w; g_tgH = h;
        }
        if (!g_tgW || !g_tgH) return;

        SetupStates(dev);
        float w = (float)g_tgW, h = (float)g_tgH, x0, y0;
        if (Together::Centered()) {     // the page: centred, scaled down to fit small back buffers
            float fit = std::min((bbW - 16.f) / w, (bbH - 16.f) / h);
            float sc = std::min(1.f, fit);
            if (bbH >= 1400) sc = std::min(fit, bbH * 0.7f / h);   // and up on very big screens
            if (sc != 1.f) { dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); }
            w *= sc; h *= sc;
            x0 = (float)(int)((bbW - w) / 2); y0 = (float)(int)((bbH - h) / 2);
            // dim the game behind it
            dev->SetTexture(0, nullptr);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
            const DWORD dim = 0x90000000; const float W = (float)bbW, H = (float)bbH;
            Vtx q[4] = { { -.5f, -.5f, 0, 1, dim, 0, 0 }, { W - .5f, -.5f, 0, 1, dim, 0, 0 },
                         { -.5f, H - .5f, 0, 1, dim, 0, 0 }, { W - .5f, H - .5f, 0, 1, dim, 0, 0 } };
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
        } else {                        // the hint: bottom left
            x0 = 12.f; y0 = (float)bbH - h - 12.f;
        }
        const float u1 = (float)g_tgW / TG_W, v1 = (float)g_tgH / TG_H;
        dev->SetTexture(0, g_tgTex);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        const DWORD fg = 0xFFFFFFFF;
        Vtx tq[4] = {
            { x0 - .5f,     y0 - .5f,     0, 1, fg, 0,  0  },
            { x0 + w - .5f, y0 - .5f,     0, 1, fg, u1, 0  },
            { x0 - .5f,     y0 + h - .5f, 0, 1, fg, 0,  v1 },
            { x0 + w - .5f, y0 + h - .5f, 0, 1, fg, u1, v1 },
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, tq, sizeof(Vtx));
    }

    // ---- name tags ([UI] NameTags): the over-the-chevron tags, the minimap's and the pursuit bars' ----
    // Each tag's text is drawn once (GDI, white) into a cell of one texture and tinted when drawn.
    constexpr int TAG_TW = 512, TAG_TH = 256, TAG_CW = 96, TAG_CH = 32, TAG_COLS = TAG_TW / TAG_CW;
    constexpr int TAG_CELLS = TAG_COLS * (TAG_TH / TAG_CH);
    IDirect3DTexture9* g_tagTex = nullptr;
    char g_tagText[TAG_CELLS][4] = {}; int g_tagW[TAG_CELLS] = {}; int g_tagN = 0;
    Overlay::HudTag g_hudTag[Overlay::TagGroups][Overlay::MAX_HUD_TAGS];
    int g_hudTagN[Overlay::TagGroups] = {}; DWORD g_hudTagAt[Overlay::TagGroups] = {};
    constexpr DWORD kHudTagKeepMs = 250;       // a group not set again for this long is gone

    // the cell holding this text (drawn into a free one when new; a full texture starts over), -1 none
    int TagCell(IDirect3DDevice9* dev, const char* text) {
        for (int i = 0; i < g_tagN; ++i) if (!strcmp(g_tagText[i], text)) return i;
        if (!g_tagTex) {
            if (FAILED(dev->CreateTexture(TAG_TW, TAG_TH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tagTex, nullptr))) { g_tagTex = nullptr; return -1; }
            g_tagN = 0;
        }
        if (g_tagN >= TAG_CELLS) g_tagN = 0;
        int c = g_tagN;
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = TAG_CW; bi.bmiHeader.biHeight = -TAG_CH;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (!bmp || !bits) { if (bmp) DeleteObject(bmp); if (dc) DeleteDC(dc); return -1; }
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        HFONT font = CreateFontA(-26, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
        HGDIOBJ oldFont = SelectObject(dc, font);
        memset(bits, 0, TAG_CW * TAG_CH * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT rc{ 0, 0, TAG_CW, TAG_CH };
        DrawTextA(dc, text, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT calc{ 0, 0, TAG_CW, TAG_CH };
        DrawTextA(dc, text, -1, &calc, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        GdiFlush();
        bool ok = false;
        RECT cell{ (c % TAG_COLS) * TAG_CW, (c / TAG_COLS) * TAG_CH, (c % TAG_COLS + 1) * TAG_CW, (c / TAG_COLS + 1) * TAG_CH };
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(g_tagTex->LockRect(0, &lr, &cell, 0))) {
            const uint32_t* src = (const uint32_t*)bits;
            for (int y = 0; y < TAG_CH; ++y) {
                uint32_t* dst = (uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch);
                for (int x = 0; x < TAG_CW; ++x) dst[x] = ((src[y * TAG_CW + x] & 0xFF) << 24) | 0x00FFFFFF;
            }
            g_tagTex->UnlockRect(0);
            ok = true;
        }
        SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
        DeleteObject(font); DeleteObject(bmp); DeleteDC(dc);
        if (!ok) return -1;
        strncpy_s(g_tagText[c], text, 3);
        g_tagW[c] = std::max(1, std::min((int)calc.right, TAG_CW));
        ++g_tagN;
        return c;
    }

    // one tag: (ax, ay) the anchor point in pixels, h the box height in pixels; kept on screen
    void DrawTag(IDirect3DDevice9* dev, float W, float H, const char* text, uint32_t color, float ax, float ay, float h,
                 Overlay::TagAnchor a, uint8_t alpha = 255) {
        if (!text[0] || h < 4.f || !alpha) return;
        int c = TagCell(dev, text);
        if (c < 0) return;
        const float sc = h / TAG_CH, tw = g_tagW[c] * sc, pad = 3.f * sc + 1.f;
        float x0 = a == Overlay::TagAnchor::Left ? ax - tw - pad : a == Overlay::TagAnchor::Right ? ax + pad : ax - tw / 2;
        float y0 = a == Overlay::TagAnchor::Above ? ay - h : ay - h / 2;
        x0 = std::max(pad, std::min(x0, W - tw - pad));
        y0 = std::max(0.f, std::min(y0, H - h));
        x0 = floorf(x0); y0 = floorf(y0);
        SetupStates(dev);
        dev->SetTexture(0, nullptr);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
        const DWORD bg = (DWORD)(0xA8 * alpha / 255) << 24;
        Vtx q[4] = { { x0 - pad - .5f, y0 - .5f, 0, 1, bg, 0, 0 }, { x0 + tw + pad - .5f, y0 - .5f, 0, 1, bg, 0, 0 },
                     { x0 - pad - .5f, y0 + h - .5f, 0, 1, bg, 0, 0 }, { x0 + tw + pad - .5f, y0 + h - .5f, 0, 1, bg, 0, 0 } };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
        dev->SetTexture(0, g_tagTex);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        const float u0 = (float)((c % TAG_COLS) * TAG_CW) / TAG_TW, v0 = (float)((c / TAG_COLS) * TAG_CH) / TAG_TH;
        const float u1 = u0 + (float)g_tagW[c] / TAG_TW, v1 = v0 + (float)TAG_CH / TAG_TH;
        const DWORD fg = ((DWORD)alpha << 24) | (color ? (color & 0x00FFFFFF) : 0x00FFFFFF);
        Vtx t[4] = { { x0 - .5f, y0 - .5f, 0, 1, fg, u0, v0 }, { x0 + tw - .5f, y0 - .5f, 0, 1, fg, u1, v0 },
                     { x0 - .5f, y0 + h - .5f, 0, 1, fg, u0, v1 }, { x0 + tw - .5f, y0 + h - .5f, 0, 1, fg, u1, v1 } };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, t, sizeof(Vtx));
        dev->SetTexture(0, nullptr);
    }

    // The HUD's 640x480 units -> pixels: stretched over the whole screen as the plain game draws it; with the
    // Widescreen Fix loaded, 4:3 in the middle (bottom-centre parts such as the pursuit bars are where they
    // were either way).
    void HudToScreen(float x, float y, float W, float H, float& sx, float& sy) {
        static int wsf = -1;
        if (wsf < 0) wsf = GetModuleHandleA("NFSMostWanted.WidescreenFix.asi") ? 1 : 0;
        const float ys = H / 480.f, xs = wsf ? ys : W / 640.f;
        sx = W / 2 + x * xs; sy = H / 2 + y * ys;
    }
    void DrawHudTags(IDirect3DDevice9* dev, UINT bbW, UINT bbH) {
        const DWORD now = GetTickCount();
        const float W = (float)bbW, H = (float)bbH;
        for (int g = 0; g < Overlay::TagGroups; ++g) {
            Overlay::HudTag t[Overlay::MAX_HUD_TAGS]; int n;
            EnterCriticalSection(&g_textCs);
            n = now - g_hudTagAt[g] <= kHudTagKeepMs ? g_hudTagN[g] : 0;
            for (int i = 0; i < n; ++i) t[i] = g_hudTag[g][i];
            LeaveCriticalSection(&g_textCs);
            for (int i = 0; i < n; ++i) {
                float sx, sy;
                HudToScreen(t[i].x, t[i].y, W, H, sx, sy);
                DrawTag(dev, W, H, t[i].text, t[i].color, sx, sy, t[i].h * H / 480.f, t[i].anchor, t[i].alpha);
            }
        }
    }

    // ---- the player markers (marker.inl sets them every frame) ----
    // The game's thin chevron (ARROW_SKINNIER, white with a dark rim; its tip is on the texture's left
    // edge) tinted with the partner's paint colour, see-through: over their car pointing down, or at the
    // edge of the screen pointing at them. Without the texture, a drawn chevron of the same shape.
    Overlay::Marker g_marker[Overlay::MAX_MARKERS];
    bool AnyMarker() { for (const auto& m : g_marker) if (m.show) return true; return false; }
    bool AnyHudTag() {                  // a tag group set lately (the pursuit bars' tags show with no chevron on screen too)
        const DWORD now = GetTickCount();
        for (int g = 0; g < Overlay::TagGroups; ++g) if (g_hudTagN[g] && now - g_hudTagAt[g] <= kHudTagKeepMs) return true;
        return false;
    }
    constexpr DWORD kMarkerAlpha = 0x99;     // ~60 %
    void DrawMarker(IDirect3DDevice9* dev, UINT bbW, UINT bbH, int i) {
        Overlay::Marker m;
        EnterCriticalSection(&g_textCs);
        m = g_marker[i];
        LeaveCriticalSection(&g_textCs);
        if (!m.show || !bbW || !bbH) return;
        const float W = (float)bbW, H = (float)bbH;
        const float size = 0.06f * H * m.scale, s = size / 2;
        float cx, cy, fx, fy;                                       // centre, and the way the tip points
        if (!NetUtil::MarkerOnBox(m.place, W, H, s, &cx, &cy, &fx, &fy)) return;   // over the car: the tip at the point
        const float px = -fy, py = fx;                              // across the chevron
        DWORD rgb = m.color ? (m.color & 0x00FFFFFF) : 0x00FFFFFF;
        DWORD col = (kMarkerAlpha << 24) | rgb;

        SetupStates(dev);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        auto P = [&](float u, float v, float& x, float& y) {        // texture (u, v) -> screen; u = 0 is the tip
            x = cx + fx * (s - 2 * s * u) + px * (2 * s * v - s);
            y = cy + fy * (s - 2 * s * u) + py * (2 * s * v - s);
        };
        if (m.tex) {
            Vtx q[4];
            const float uv[4][2] = { {0, 0}, {1, 0}, {0, 1}, {1, 1} };
            for (int i = 0; i < 4; ++i) { P(uv[i][0], uv[i][1], q[i].x, q[i].y); q[i].x -= .5f; q[i].y -= .5f;
                                          q[i].z = 0; q[i].rhw = 1; q[i].color = col; q[i].u = uv[i][0]; q[i].v = uv[i][1]; }
            dev->SetTexture(0, (IDirect3DBaseTexture9*)m.tex);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
            dev->SetTexture(0, nullptr);
        } else {
            // two slanted bars meeting at the tip, a dark rim first
            dev->SetTexture(0, nullptr);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
            auto Arm = [&](float vTop, DWORD c, float grow) {
                // a parallelogram from the tip (u 0.15, v 0.5) to the back corner (u 0.75, v vTop), 0.22 thick along u
                float pts[4][2] = { {0.15f - grow, 0.5f}, {0.37f + grow, 0.5f}, {0.75f - grow, vTop}, {0.97f + grow, vTop} };
                Vtx q[4];
                for (int i = 0; i < 4; ++i) { P(pts[i][0], pts[i][1], q[i].x, q[i].y); q[i].z = 0; q[i].rhw = 1; q[i].color = c; q[i].u = q[i].v = 0; }
                dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
            };
            DWORD rim = (kMarkerAlpha << 24);
            Arm(0.08f, rim, 0.05f); Arm(0.92f, rim, 0.05f);
            Arm(0.12f, col, 0.f);   Arm(0.88f, col, 0.f);
        }
        if (m.tag[0]) {                     // the name tag over the chevron (under it at the top edge)
            float th = std::max(H * 0.022f, std::min(size * 0.42f, H * 0.034f));
            if (cy - s - th >= 0.f) DrawTag(dev, W, H, m.tag, rgb, cx, cy - s, th, Overlay::TagAnchor::Above);
            else DrawTag(dev, W, H, m.tag, rgb, cx, cy + s + th, th, Overlay::TagAnchor::Above);
        }
    }

    IDirect3DStateBlock9* g_sb = nullptr; IDirect3DDevice9* g_sbDev = nullptr;

    // Draw onto the back buffer right before the frame is presented, so it is always on top and
    // always on screen, no matter which offscreen targets the game used during the frame.
    void DrawOnBackBuffer(IDirect3DDevice9* dev) {
        IDirect3DSurface9 *oldRT = nullptr, *oldDS = nullptr, *bb = nullptr;
        D3DVIEWPORT9 oldVp;
        dev->GetViewport(&oldVp);
        if (FAILED(dev->GetRenderTarget(0, &oldRT))) oldRT = nullptr;
        if (FAILED(dev->GetDepthStencilSurface(&oldDS))) oldDS = nullptr;
        if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) {
            if (oldRT) oldRT->Release();
            if (oldDS) oldDS->Release();
            return;
        }
        dev->SetRenderTarget(0, bb);       // also resets the viewport to the full back buffer
        dev->SetDepthStencilSurface(nullptr);

        D3DSURFACE_DESC bd{}; bb->GetDesc(&bd);
        // the game's render states, saved once for all our drawing (one block, kept; rebuilt after a Reset)
        if (g_sb && g_sbDev != dev) { g_sb->Release(); g_sb = nullptr; }
        if (!g_sb && SUCCEEDED(dev->CreateStateBlock(D3DSBT_ALL, &g_sb))) g_sbDev = dev;
        else if (g_sb && FAILED(g_sb->Capture())) { g_sb->Release(); g_sb = nullptr; }
        if (g_sb && SUCCEEDED(dev->BeginScene())) {
            for (int i = 0; i < Overlay::MAX_MARKERS; ++i) DrawMarker(dev, bd.Width, bd.Height, i);
            DrawHudTags(dev, bd.Width, bd.Height);
            if (g_visible) DrawOverlay(dev);
            DrawTogether(dev, bd.Width, bd.Height);
            dev->EndScene();
            g_sb->Apply();
        }

        if (g_frames == 1 || g_frames % 3600 == 0) {
            D3DSURFACE_DESC d{}; bb->GetDesc(&d);
            LOG("Overlay: frame %u, back buffer %ux%u, text %s", g_frames, d.Width, d.Height, g_texText.empty() ? "empty" : "set");
        }

        dev->SetRenderTarget(0, oldRT ? oldRT : bb);
        dev->SetDepthStencilSurface(oldDS);
        dev->SetViewport(&oldVp);
        if (oldRT) oldRT->Release();
        if (oldDS) oldDS->Release();
        bb->Release();
    }

    Present_t g_realPresent = nullptr; // first (d3d9.dll) Present we ever saw
    Reset_t   g_realReset = nullptr;
    bool      g_inPresent = false;

    // ---- hide the Windows cursor over the game (the game draws its own) ----
    // In windowed / borderless mode the system arrow stays visible on top of the game's cursor.
    HWND    g_gameWnd = nullptr;
    WNDPROC g_origWndProc = nullptr;
    bool    g_wndUnicode = false;

    void (*g_onClose)() = nullptr;

    LRESULT CALLBACK CursorWndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        // Alt+F4 / X button / game quit: let the other player know right away.
        if ((msg == WM_CLOSE || msg == WM_DESTROY || (msg == WM_ENDSESSION && w) || (msg == WM_SYSCOMMAND && (w & 0xFFF0) == SC_CLOSE)) && g_onClose) {
            static int logged = 0;
            if (logged++ < 4) LOG("Window: closing message %04X (w %08X l %08X) from %p", msg, (unsigned)w, (unsigned)l, _ReturnAddress());
            if (msg == WM_DESTROY) Game::LogStack("Window: WM_DESTROY");   // who destroyed it (the exe: its exit flag was set)
            g_onClose();
        }
        // Our Together page reads the keyboard itself. Its typed characters must not reach the game as
        // well: in the main menu a 'q' / 'Q' opens the game's "Quit?" dialog (0x62799A4C, exitutil.h),
        // which the next Enter on our page would answer.
        if (msg == WM_CHAR && Together::IsOpen()) return 0;
        // A device was plugged in / removed (USB or Bluetooth pad): the hot-plug check runs on the next frames.
        if (msg == WM_DEVICECHANGE) Pad::OnDeviceChange();
        // Hide only while the game is the active window; a background game window can still get
        // WM_SETCURSOR when the pointer passes over it, and must not hide the user's cursor then.
        if (msg == WM_SETCURSOR && LOWORD(l) == HTCLIENT && g_cfg.hideCursor && GetForegroundWindow() == h) {
            SetCursor(nullptr);
            return TRUE;
        }
        // Losing focus (alt-tab, another window clicked): put the normal arrow back right away.
        if ((msg == WM_ACTIVATEAPP && !w) || msg == WM_KILLFOCUS || (msg == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE))
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return g_wndUnicode ? CallWindowProcW(g_origWndProc, h, msg, w, l)
                            : CallWindowProcA(g_origWndProc, h, msg, w, l);
    }

    void UpdateCursor(IDirect3DDevice9* dev) {
        if (!g_gameWnd) {
            D3DDEVICE_CREATION_PARAMETERS cp{};
            if (FAILED(dev->GetCreationParameters(&cp)) || !cp.hFocusWindow) return;
            g_gameWnd = cp.hFocusWindow;
            g_wndUnicode = IsWindowUnicode(g_gameWnd) != FALSE;
            g_origWndProc = (WNDPROC)(g_wndUnicode
                ? SetWindowLongPtrW(g_gameWnd, GWLP_WNDPROC, (LONG_PTR)&CursorWndProc)
                : SetWindowLongPtrA(g_gameWnd, GWLP_WNDPROC, (LONG_PTR)&CursorWndProc));
            LOG("Cursor: subclassed game window %p (orig proc %p)", g_gameWnd, g_origWndProc);
        }
        if (!g_cfg.hideCursor) return;
        static uint32_t nextLook = 0;
        if (!Tick::Every(GetTickCount(), nextLook, 100)) return;
        // WM_SETCURSOR only arrives when the mouse moves; also clear it while the game is focused
        // and the pointer is inside its client area (e.g. right after alt-tabbing back).
        // Only when the game is foreground AND the pointer is over the game's client area AND no
        // other window sits under the pointer (e.g. an always-on-top window above the game).
        if (GetForegroundWindow() != g_gameWnd) return;
        POINT pt; RECT rc;
        if (!GetCursorPos(&pt) || WindowFromPoint(pt) != g_gameWnd) return;
        POINT cp = pt;
        if (ScreenToClient(g_gameWnd, &cp) && GetClientRect(g_gameWnd, &rc) && PtInRect(&rc, cp))
            SetCursor(nullptr);
    }

    // test command "stack": the game's return addresses on the stack of the next Present call (which loop
    // is drawing this frame, e.g. a loading screen that waits): values in the exe's code that follow a call
    volatile LONG g_stackReq = 0;
    void LogStackOnce() {
        char here = 0;
        const uint8_t* sp = (const uint8_t*)&here;
        const uint8_t* top = (const uint8_t*)((NT_TIB*)NtCurrentTeb())->StackBase;
        char line[1024]; int n = 0, found = 0;
        n += sprintf_s(line + n, sizeof(line) - n, "Stack:");
        for (const uint8_t* p = (const uint8_t*)((uintptr_t)sp & ~3u); p + 4 <= top && found < 48; p += 4) {
            uint32_t a = *(const uint32_t*)p;
            if (a < 0x401005 || a > 0x8A0000) continue;
            const uint8_t* c = (const uint8_t*)a;
            bool afterCall = c[-5] == 0xE8 || c[-6] == 0xFF || c[-2] == 0xFF || c[-3] == 0xFF;
            if (!afterCall) continue;
            n += sprintf_s(line + n, sizeof(line) - n, " %06X@%X", a, (unsigned)(p - sp));
            ++found;
            if (n > (int)sizeof(line) - 24) break;
        }
        LOG("%s", line);
    }

    HRESULT STDMETHODCALLTYPE hk_Present(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) {
        if (g_inPresent) return g_realPresent(dev, src, dst, wnd, dirty); // someone chained back into us
        g_inPresent = true;
        UpdateCursor(dev);
        if (InterlockedExchange(&g_stackReq, 0)) { __try { LogStackOnce(); } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Stack: walk failed"); } }
        IDirect3DDevice9* gameDev = nullptr;
        Mem::Read(0x982BDC, gameDev);
        if (gameDev && gameDev != g_dev) {
            LOG("Game device changed %p -> %p", g_dev, gameDev);
            if (g_tex) { g_tex->Release(); g_tex = nullptr; }
            if (g_tgTex) { g_tgTex->Release(); g_tgTex = nullptr; }
            if (g_tagTex) { g_tagTex->Release(); g_tagTex = nullptr; } g_tagN = 0;
            if (g_sb) { g_sb->Release(); g_sb = nullptr; }
            g_dev = gameDev;
        }
        if (dev == g_dev) {
            ++g_frames;
            if (g_cb) g_cb(dev);
            if (!g_shotPath.empty() && !g_shotOverlay) { SaveBackBuffer(dev, g_shotPath); g_shotPath.clear(); }   // before our overlay
            if (g_visible || Together::Visible() || AnyMarker() || AnyHudTag()) DrawOnBackBuffer(dev);   // markers and tags draw with the overlay hidden too
            if (!g_shotPath.empty() && g_shotOverlay) { SaveBackBuffer(dev, g_shotPath); g_shotPath.clear(); }
        }
        HRESULT hr = o_Present(dev, src, dst, wnd, dirty);
        g_inPresent = false;
        return hr;
    }

    HRESULT STDMETHODCALLTYPE hk_Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
        // our textures are D3DPOOL_MANAGED; the saved state block goes (made again on the next frame)
        if (g_sb) { g_sb->Release(); g_sb = nullptr; }
        HRESULT hr = o_Reset(dev, pp);
        LOG("Device Reset -> 0x%08X", (unsigned)hr);
        return hr;
    }

    void HookDevice(IDirect3DDevice9* dev) {
        void** vt = *(void***)dev;
        if (vt[17] != (void*)&hk_Present) {
            void* prevP = Mem::PatchPointer(&vt[17], (void*)&hk_Present);
            if (prevP != (void*)&hk_Present) o_Present = (Present_t)prevP;
            if (!g_realPresent) g_realPresent = o_Present;
            LOG("Hooked Present in vtable %p (prev %p)", vt, prevP);
        }
        if (vt[16] != (void*)&hk_Reset) {
            void* prevR = Mem::PatchPointer(&vt[16], (void*)&hk_Reset);
            if (prevR != (void*)&hk_Reset) o_Reset = (Reset_t)prevR;
            if (!g_realReset) g_realReset = o_Reset;
            LOG("Hooked Reset in vtable %p (prev %p)", vt, prevR);
        }
    }

    HRESULT STDMETHODCALLTYPE hk_CreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND wnd, DWORD flags,
                                              D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
        HRESULT hr = o_CreateDevice(d3d, adapter, type, wnd, flags, pp, out);
        LOG("CreateDevice -> 0x%08X (%ux%u windowed=%d)", (unsigned)hr,
            pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0, pp ? pp->Windowed : -1);
        if (SUCCEEDED(hr) && out && *out) {
            if (g_tex) { g_tex->Release(); g_tex = nullptr; } // new device: drop old textures
            if (g_tgTex) { g_tgTex->Release(); g_tgTex = nullptr; }
            if (g_tagTex) { g_tagTex->Release(); g_tagTex = nullptr; } g_tagN = 0;
            if (g_sb) { g_sb->Release(); g_sb = nullptr; }
            g_dev = *out;
            HookDevice(g_dev);
        }
        return hr;
    }

    IDirect3D9* WINAPI hk_Direct3DCreate9(UINT sdk) {
        IDirect3D9* d3d = o_Direct3DCreate9(sdk);
        LOG("Direct3DCreate9(%u) -> %p", sdk, d3d);
        if (d3d && !o_CreateDevice) {
            void** vt = *(void***)d3d;
            o_CreateDevice = (CreateDevice_t)Mem::PatchPointer(&vt[16], (void*)&hk_CreateDevice);
        }
        return d3d;
    }
}

// Background check (4x per second): something (d3d9 runtime / another mod) restores the original
// Present pointer during startup, so we re-hook when that happens. Logs hook health once a minute and re-hooks if another mod or the game
// replaced our vtable entries or switched to a new device.
static DWORD WINAPI Watchdog(LPVOID) {
    uint32_t lastFrames = 0;
    for (int tick = 0;; ++tick) {
        Sleep(250);
        IDirect3DDevice9* gameDev = nullptr;
        Mem::Read(0x982BDC, gameDev);
        void** vt = nullptr;
        if (gameDev) Mem::Read((uintptr_t)gameDev, vt);
        void* slot17 = nullptr;
        if (vt) Mem::Read((uintptr_t)&vt[17], slot17);
        bool hooked = slot17 == (void*)&hk_Present;
        if (!hooked || tick % 240 == 0) // on re-hook, and once a minute
            LOG("watchdog: frames %u (+%u)  gameDev %p  ourDev %p  vt %p  Present slot %p %s",
                g_frames, g_frames - lastFrames, gameDev, g_dev, vt, slot17, hooked ? "(ours)" : "(NOT OURS)");
        lastFrames = g_frames;
        if (gameDev && vt && !hooked && o_Present) {
            LOG("watchdog: re-hooking device %p", gameDev);
            HookDevice(gameDev);
        }
    }
    return 0;
}

void Overlay::RequestStack() { InterlockedExchange(&g_stackReq, 1); }
bool Overlay::InstallHooks() {
    void** slot = (void**)IAT_Direct3DCreate9;
    if (!Mem::IsReadable(slot, 4)) { LOG("IAT slot not readable - wrong exe version?"); return false; }
    o_Direct3DCreate9 = (Direct3DCreate9_t)Mem::PatchPointer(slot, (void*)&hk_Direct3DCreate9);
    LOG("Hooked Direct3DCreate9 IAT (orig %p)", o_Direct3DCreate9);
    if (HANDLE th = CreateThread(nullptr, 0, Watchdog, nullptr, 0, nullptr)) CloseHandle(th);
    return o_Direct3DCreate9 != nullptr;
}

void Overlay::SetFrameCallback(FrameCallback cb) { g_cb = cb; }
void Overlay::SetMarker(const Marker& m, int i) {
    if (i < 0 || i >= MAX_MARKERS) return;
    EnterCriticalSection(&g_textCs);
    g_marker[i] = m;
    LeaveCriticalSection(&g_textCs);
}

void Overlay::SetText(const std::string& text) {
    EnterCriticalSection(&g_textCs);
    g_text = text;
    LeaveCriticalSection(&g_textCs);
}

void Overlay::SetVisible(bool v) { g_visible = v; }
void Overlay::Screenshot(const std::string& path, bool withOverlay) { g_shotOverlay = withOverlay; g_shotPath = path; }
bool Overlay::IsVisible() { return g_visible; }

void Overlay::SetHudTags(TagGroup g, const HudTag* t, int n) {
    if (g < 0 || g >= TagGroups) return;
    if (n > MAX_HUD_TAGS) n = MAX_HUD_TAGS;
    EnterCriticalSection(&g_textCs);
    for (int i = 0; i < n; ++i) { g_hudTag[g][i] = t[i]; g_hudTag[g][i].text[3] = 0; }
    g_hudTagN[g] = n < 0 ? 0 : n;
    g_hudTagAt[g] = GetTickCount();
    LeaveCriticalSection(&g_textCs);
}
IDirect3DDevice9* Overlay::Device() { return g_dev; }
HWND Overlay::GameWindow() { return g_gameWnd; }
void Overlay::SetCloseCallback(void (*cb)()) { g_onClose = cb; }
