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
    // tag: the player's name tag ([UI] NameTags, 3 letters), drawn over the chevron; empty = none.
    struct Marker { bool show = false; NetUtil::MarkerPlace place{}; float scale = 1; uint32_t color = 0; void* tex = nullptr; char tag[4] = {}; };
    constexpr int MAX_MARKERS = MAX_PLAYERS;
    void SetMarker(const Marker& m, int i = 0);

    // Name tags at places of the game's HUD (the minimap blips, the pursuit bars): x, y in the HUD's 640x480
    // units around the screen centre (+y down), h the text height in them. Above: centred over (x, y);
    // Left / Right: ending at / starting from x, centred on y. Each group (TagGroup) is replaced as a whole
    // and shows while it is set again within a few frames (so it goes when the HUD stops drawing it).
    enum class TagAnchor : uint8_t { Above, Left, Right };
    struct HudTag { char text[4] = {}; uint32_t color = 0; float x = 0, y = 0, h = 8; TagAnchor anchor = TagAnchor::Above;
                    uint8_t alpha = 255; };   // alpha: as the HUD part it belongs to
    enum TagGroup { TagsMinimap, TagsBars, TagGroups };
    constexpr int MAX_HUD_TAGS = MAX_PLAYERS;
    void SetHudTags(TagGroup g, const HudTag* t, int n);

    IDirect3DDevice9* Device();
    HWND GameWindow();
    void SetCloseCallback(void (*cb)());   // called when the game window gets a close/destroy message
}
