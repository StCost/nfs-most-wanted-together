#pragma once
#include <d3d9.h>
#include <string>
#include <cstdint>
#include "netutil.h"

namespace Overlay {
    // Installs the Direct3DCreate9 IAT hook. Call from DllMain/early init.
    bool InstallHooks();

    // Called once per frame from EndScene, on the game's render thread.
    using FrameCallback = void(*)(IDirect3DDevice9* dev);
    void SetFrameCallback(FrameCallback cb);

    // Text to show in the top-left corner (multi-line, '\n' separated).
    void SetText(const std::string& text);
    void SetVisible(bool v);
    void RequestStack();                      // test: log the game's return addresses at the next frame
    void Screenshot(const std::string& path, bool withOverlay = false);   // save the next frame as a BMP (test tool)   // draw even when hidden (notifications)
    bool IsVisible();

    // The player markers (marker.inl sets them every frame): a tinted chevron over each other player's car, or at
    // the screen edge pointing at them (place: NetUtil::ProjectMarker). tex = the game's texture (IDirect3DTexture9*),
    // or null for a drawn one. Marker i is player slot i's.
    struct Marker { bool show = false; NetUtil::MarkerPlace place{}; float scale = 1; uint32_t color = 0; void* tex = nullptr; };
    constexpr int MAX_MARKERS = MAX_PLAYERS;
    void SetMarker(const Marker& m, int i = 0);

    IDirect3DDevice9* Device();
    HWND GameWindow();
    void SetCloseCallback(void (*cb)());   // called when the game window gets a close/destroy message
}
