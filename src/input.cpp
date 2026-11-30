#define DIRECTINPUT_VERSION 0x0800
#include <vector>
#include <algorithm>
#include <string>
#include <windows.h>
#include <dinput.h>
#include <psapi.h>
#include <cctype>
#include <cstring>
#include <cstdio>
#include "input.h"
#include "config.h"
#include "log.h"
#include "mem.h"
#include "overlay.h"
#include "together.h"
#include "nativeui.h"
#include "feutil.h"
#include "hookutil.h"

#ifdef MWT_DEVTOOLS
namespace {
    // tap state (Input::Tap)
    unsigned char g_dik = 0;
    bool     g_down = false;        // key currently held
    DWORD    g_downAt = 0;
}
#endif

// DirectInput device hooks (GetDeviceState / GetDeviceData on the game's own devices). They read nothing
// else: the Together settings page (together.cpp) takes the keys the game just polled from its keyboard
// (only while the game is focused - the game's devices are foreground-only) and, while the page is open,
// the game gets no keys and no pad buttons, so its menus don't move under the page. Dev builds also have
// the test command "key" here.
// speed.exe v1.3: import address table slot for DINPUT8!DirectInput8Create (verified from the import table)
static constexpr uintptr_t IAT_DirectInput8Create = 0x89001C;

namespace {
    // GUID_SysKeyboard {6F1D2B61-D5A0-11CF-BFC7-444553540000}
    const GUID kSysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

    using DI8Create_t      = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    using CreateDevice_t   = HRESULT(STDMETHODCALLTYPE*)(void* di, REFGUID, void** dev, LPUNKNOWN);
    using GetState_t       = HRESULT(STDMETHODCALLTYPE*)(void* dev, DWORD cb, LPVOID data);
    using GetData_t        = HRESULT(STDMETHODCALLTYPE*)(void* dev, DWORD cbObj, LPDIDEVICEOBJECTDATA rg, LPDWORD inOut, DWORD flags);

    DI8Create_t    o_DI8Create = nullptr;
    CreateDevice_t o_CreateDevice = nullptr;
    // Device vtables: the keyboard and the mouse usually share one, but not on every PC - each is
    // hooked once, with its own originals (a call is passed on to the original of its device's vtable).
    HookUtil::VtableOriginals<GetState_t> g_stateOrig;
    HookUtil::VtableOriginals<GetData_t>  g_dataOrig;

    void* g_keyboard = nullptr;   // the game's keyboard device
    unsigned char g_kb[256] = {}; // last polled keyboard state (not swallowed)

#ifdef MWT_DEVTOOLS
    volatile unsigned char g_bgKey = 0; volatile DWORD g_bgKeyAt = 0, g_bgKeyHold = 120;   // test command "key" (no focus needed)
#endif
    bool     g_loggedState = false, g_loggedData = false;

    // While the Together page is open: no buttons / d-pad for the game from a pad (DIJOYSTATE / DIJOYSTATE2
    // layout; the sticks stay as they are - their centre depends on the range the game set)
    void ClearPad(DWORD cb, LPVOID data) {
        if (cb == sizeof(DIJOYSTATE) || cb == sizeof(DIJOYSTATE2)) {
            auto* js = (DIJOYSTATE*)data;
            for (DWORD& pov : js->rgdwPOV) pov = 0xFFFFFFFF;
            memset(js->rgbButtons, 0, sizeof(js->rgbButtons));
            if (cb == sizeof(DIJOYSTATE2)) memset(((DIJOYSTATE2*)data)->rgbButtons, 0, sizeof(((DIJOYSTATE2*)data)->rgbButtons));
        }
    }

    HRESULT STDMETHODCALLTYPE hk_GetState(void* dev, DWORD cb, LPVOID data) {
        GetState_t o_GetState = dev ? g_stateOrig.Find(*(void**)dev) : nullptr;
        if (!o_GetState) return DIERR_NOTINITIALIZED;
        HRESULT hr = o_GetState(dev, cb, data);
        if (dev == g_keyboard && cb == 256 && data) {
            if (!g_loggedState) { g_loggedState = true; LOG("Input: game polls keyboard with GetDeviceState"); }
#ifdef MWT_DEVTOOLS
            // (normal taps go through SendInput, see Input::Tap.) Test command "key": a key the game sees
            // even without focus - the device state is filled in for ~120 ms, then left up for ~120 ms
            if (g_bgKey) {
                DWORD t = GetTickCount() - g_bgKeyAt;
                if (t < g_bgKeyHold) { if (FAILED(hr)) { memset(data, 0, 256); hr = DI_OK; } ((unsigned char*)data)[g_bgKey] = 0x80; }
                else if (t < g_bgKeyHold + 120) { if (FAILED(hr)) { memset(data, 0, 256); hr = DI_OK; } ((unsigned char*)data)[g_bgKey] = 0; }
                else g_bgKey = 0;
            }
#endif
            if (SUCCEEDED(hr)) {
                memcpy(g_kb, data, 256);   // real keys, before anything is filtered or swallowed
                NativeUI::FilterKeyboardState((uint8_t*)data);
                Together::OnKeyboard((const uint8_t*)data);
            }
            if (Together::CapturesInput()) { memset(data, 0, 256); }
        } else if (data && SUCCEEDED(hr) && (Together::CapturesInput() || NativeUI::CapturesPad())) {
            ClearPad(cb, data);
        }
        return hr;
    }

    HRESULT STDMETHODCALLTYPE hk_GetData(void* dev, DWORD cbObj, LPDIDEVICEOBJECTDATA rg, LPDWORD inOut, DWORD flags) {
        GetData_t o_GetData = dev ? g_dataOrig.Find(*(void**)dev) : nullptr;
        if (!o_GetData) return DIERR_NOTINITIALIZED;
        HRESULT hr = o_GetData(dev, cbObj, rg, inOut, flags);
        if (dev == g_keyboard && SUCCEEDED(hr) && !g_loggedData && rg && inOut && *inOut) { g_loggedData = true; LOG("Input: game reads keyboard with GetDeviceData"); }
        if (dev == g_keyboard && SUCCEEDED(hr) && rg && inOut) {
            DWORD n = *inOut;
            for (DWORD i = 0; i < n; ++i) {
                auto* ev = (LPDIDEVICEOBJECTDATA)((char*)rg + i * cbObj);
                if (ev->dwOfs < 256) g_kb[ev->dwOfs] = (unsigned char)(ev->dwData & 0x80);
            }
        }
        if (dev == g_keyboard && SUCCEEDED(hr) && rg && inOut && !(flags & DIGDD_PEEK))
            NativeUI::FilterKeyboardData(rg, (unsigned*)inOut, (unsigned)cbObj);
        if (SUCCEEDED(hr) && inOut && !(flags & DIGDD_PEEK) && Together::CapturesInput()) *inOut = 0;   // the page has the input
        return hr;
    }

    // Hook a device's GetDeviceState / GetDeviceData, once per vtable. 1.7.3 - 1.7.6 hooked only the
    // first device's vtable: where the keyboard had its own, the mod never saw its keys (Enter on the
    // Together screen reached the menus, which played the screen's exit over the IP entry).
    void HookDevice(void* dev, bool keyboard) {
        void** vt = *(void***)dev;
        if (g_stateOrig.Has(vt)) {
            if (keyboard) LOG("Input: keyboard shares hooked vtable %p", vt);
            return;
        }
        if (vt[9] == (void*)&hk_GetState) return;   // (patched by us before, can't happen)
        GetState_t gs = (GetState_t)vt[9];
        GetData_t gd = (GetData_t)vt[10];
        if (!g_stateOrig.Add(vt, gs, &hk_GetState) || !g_dataOrig.Add(vt, gd, &hk_GetData)) {
            LOG("Input: could not hook device vtable %p (%d known)", vt, g_stateOrig.count);
            return;
        }
        Mem::PatchPointer(&vt[9], (void*)&hk_GetState);
        Mem::PatchPointer(&vt[10], (void*)&hk_GetData);
        LOG("Input: hooked DirectInput device vtable %p (%s)", vt, keyboard ? "keyboard" : "other device");
    }

    HRESULT STDMETHODCALLTYPE hk_CreateDevice(void* di, REFGUID guid, void** dev, LPUNKNOWN outer) {
        HRESULT hr = o_CreateDevice(di, guid, dev, outer);
        if (SUCCEEDED(hr) && dev && *dev) {
            bool kb = IsEqualGUID(guid, kSysKeyboard) != 0;
            if (kb) g_keyboard = *dev;
            HookDevice(*dev, kb); // each vtable once; we filter by device pointer
            LOG("Input: CreateDevice %s -> %p", kb ? "keyboard" : "other", *dev);
        }
        return hr;
    }

    HRESULT WINAPI hk_DI8Create(HINSTANCE inst, DWORD ver, REFIID riid, LPVOID* out, LPUNKNOWN outer) {
        HRESULT hr = o_DI8Create(inst, ver, riid, out, outer);
        if (SUCCEEDED(hr) && out && *out && !o_CreateDevice) {
            void** vt = **(void****)out;
            o_CreateDevice = (CreateDevice_t)Mem::PatchPointer(&vt[3], (void*)&hk_CreateDevice);
            LOG("Input: hooked IDirectInput8::CreateDevice");
        }
        return hr;
    }
}

bool Input::InstallHooks() {
    void** slot = (void**)IAT_DirectInput8Create;
    if (!Mem::IsReadable(slot, 4)) return false;
    o_DI8Create = (DI8Create_t)Mem::PatchPointer(slot, (void*)&hk_DI8Create);
    LOG("Input: hooked DirectInput8Create IAT (orig %p)", o_DI8Create);
    return o_DI8Create != nullptr;
}


bool Input::KeyDown(int vk) {
    if (!vk) return false;
    HWND w = Overlay::GameWindow();
    if (!w || GetForegroundWindow() != w) return false;   // only the focused game
    UINT scan = MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC_EX);
    if (!scan) scan = MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC);
    if (!scan) return false;
    unsigned dik = scan & 0xFF;
    if (scan > 0xFF) dik |= 0x80;                         // extended DIK_* codes
    if (dik >= 256) return false;
    return (g_kb[dik] & 0x80) != 0;
}

#ifdef MWT_DEVTOOLS
// Keys are sent as real keyboard events (SendInput with scan codes). The game's menus read arrow keys
// from real input only: DirectInput-state injection worked for Enter but not for arrows. SendInput goes
// to whatever window is focused, so we ONLY send while the game window is in the foreground.
// Release builds do not import SendInput: AutoStart / Macro / test taps are dev-only.
// SkipLoadComplete (dev only) confirms the profile screen through the front-end message path.
static void SendScan(unsigned char dik, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = dik & 0x7F;
    in.ki.dwFlags = KEYEVENTF_SCANCODE | ((dik & 0x80) ? KEYEVENTF_EXTENDEDKEY : 0) | (up ? KEYEVENTF_KEYUP : 0);
    SendInput(1, &in, sizeof(in));
}

void Input::TapBackground(unsigned char dik, unsigned holdMs) { g_bgKeyHold = holdMs; g_bgKeyAt = GetTickCount(); g_bgKey = dik; }

bool Input::Tap(unsigned char dik) {
    if (Busy()) return false;
    HWND w = Overlay::GameWindow();
    if (!w || GetForegroundWindow() != w) return false;   // never type into another app
    g_dik = dik;
    g_down = true;
    g_downAt = GetTickCount();
    SendScan(dik, false);
    return true;
}

bool Input::Busy() { return g_down; }

static void TapTick() {
    if (g_down && GetTickCount() - g_downAt > 120) {             // hold ~120 ms, then release
        g_down = false;
        SendScan(g_dik, true);                                    // release even if focus moved
    }
}
#else
static void TapTick() {}
#endif

// ---------------------------------------------------------------------------
// Input plugins that replace the game's DirectInput (NFS-XtendedInput, also in the 360 Stuff Pack).
// The game then has no DirectInput keyboard, so the hooks above get no keys and can't hold the pad.
// The plugin's own key and pad imports are hooked instead; our keys come from its GetAsyncKeyState.
namespace {
    using Async_t = SHORT(WINAPI*)(int);
    using KbState_t = BOOL(WINAPI*)(PBYTE);
    using XGetState_t = DWORD(WINAPI*)(DWORD, void*);
    Async_t     o_xAsync = nullptr;
    KbState_t   o_xKbState = nullptr;
    XGetState_t o_xPad = nullptr;
    HMODULE     g_plugin = nullptr;
    DWORD       g_pluginScanAt = 0, g_pluginScans = 0;
    unsigned char g_dikVk[256] = {};   // DIK_* -> virtual key
    bool  g_vkDown[256] = {};          // the real keys at the last refresh
    bool  g_vkBlock[256] = {};         // keys the game must not see now (taken by our menus)
    bool  g_focused = false;
    DWORD g_kbAt = 0;

    void BuildDikTable() {
        for (int d = 1; d < 256; ++d) {
            UINT scan = (d & 0x7F) | ((d & 0x80) ? 0xE000 : 0);
            g_dikVk[d] = (unsigned char)MapVirtualKeyA(scan, MAPVK_VSC_TO_VK_EX);
        }
        // the number pad (not extended) is its own key, not the arrow / Home / End block
        const unsigned char pad[][2] = { {0x47, VK_NUMPAD7}, {0x48, VK_NUMPAD8}, {0x49, VK_NUMPAD9}, {0x4B, VK_NUMPAD4},
            {0x4C, VK_NUMPAD5}, {0x4D, VK_NUMPAD6}, {0x4F, VK_NUMPAD1}, {0x50, VK_NUMPAD2}, {0x51, VK_NUMPAD3},
            {0x52, VK_NUMPAD0}, {0x53, VK_DECIMAL} };
        for (auto& e : pad) g_dikVk[e[0]] = e[1];
    }

    // Our keyboard state from the real keys (only while the game is focused), through the same filters
    // as on the DirectInput path; whatever they take is kept from the plugin, and so from the game.
    void RefreshKb() {
        if (g_keyboard || !o_xAsync) return;
        g_kbAt = GetTickCount();
        HWND w = Overlay::GameWindow();
        g_focused = w && GetForegroundWindow() == w;
        for (int v = 1; v < 256; ++v) g_vkDown[v] = g_focused && (o_xAsync(v) & 0x8000) != 0;
        unsigned char state[256] = {};
        for (int d = 1; d < 256; ++d) if (g_dikVk[d] && g_vkDown[g_dikVk[d]]) state[d] = 0x80;
        memcpy(g_kb, state, 256);
        NativeUI::FilterKeyboardState(state);
        Together::OnKeyboard(state);
        memset(g_vkBlock, 0, sizeof(g_vkBlock));
        for (int d = 1; d < 256; ++d)
            if ((g_kb[d] & 0x80) && !(state[d] & 0x80)) g_vkBlock[g_dikVk[d]] = true;
    }

    SHORT WINAPI hk_xAsync(int vk) {
        SHORT r = o_xAsync(vk);
        if (g_keyboard) return Together::CapturesInput() ? 0 : r;
        // once per tick, and at once when this key changed since: a new press is filtered before it is passed on
        bool in = vk > 0 && vk < 256;
        if (GetTickCount() != g_kbAt || (in && g_vkDown[vk] != (g_focused && (r & 0x8000) != 0))) RefreshKb();
        if (Together::CapturesInput() || (in && g_vkBlock[vk])) return 0;
        return r;
    }
    BOOL WINAPI hk_xKbState(PBYTE k) {
        BOOL ok = o_xKbState(k);
        if (!ok || !k) return ok;
        if (g_keyboard) { if (Together::CapturesInput()) for (int v = 0; v < 256; ++v) k[v] &= 0x7F; return ok; }
        bool changed = GetTickCount() != g_kbAt;
        for (int v = 1; v < 256 && !changed; ++v) changed = g_vkDown[v] != (g_focused && (k[v] & 0x80) != 0);
        if (changed) RefreshKb();
        bool all = Together::CapturesInput();
        for (int v = 0; v < 256; ++v) if (all || g_vkBlock[v]) k[v] &= 0x7F;   // keep the toggle bit
        return ok;
    }
    DWORD WINAPI hk_xPad(DWORD i, void* st) {
        DWORD r = o_xPad(i, st);
        if (r == ERROR_SUCCESS && st && (Together::CapturesInput() || NativeUI::CapturesPad()))
            memset((char*)st + 4, 0, 12);   // XINPUT_STATE.Gamepad: no buttons, triggers or sticks for the game
        return r;
    }

    // Point one import of module m at a hook; returns the original (nullptr: not imported).
    void* PatchImport(HMODULE m, const char* dllPrefix, const char* name, WORD ordinal, void* hook) {
        auto* base = (unsigned char*)m;
        auto* dos = (IMAGE_DOS_HEADER*)base;
        if (!Mem::IsReadable(dos, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
        auto* nt = (IMAGE_NT_HEADERS32*)(base + dos->e_lfanew);
        if (!Mem::IsReadable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
        const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!dir.VirtualAddress) return nullptr;
        size_t plen = strlen(dllPrefix);
        for (auto* d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; ++d) {
            if (_strnicmp((const char*)(base + d->Name), dllPrefix, plen) != 0) continue;
            auto* look = (IMAGE_THUNK_DATA32*)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
            auto* iat = (IMAGE_THUNK_DATA32*)(base + d->FirstThunk);
            for (; look->u1.AddressOfData; ++look, ++iat) {
                bool match;
                if (IMAGE_SNAP_BY_ORDINAL32(look->u1.Ordinal)) match = ordinal && IMAGE_ORDINAL32(look->u1.Ordinal) == ordinal;
                else match = strcmp((const char*)((IMAGE_IMPORT_BY_NAME*)(base + look->u1.AddressOfData))->Name, name) == 0;
                if (match && (void*)(uintptr_t)iat->u1.Function != hook) return Mem::PatchPointer(&iat->u1.Function, hook);
            }
        }
        return nullptr;
    }

    // ASI plugins are loaded before the first frame; look a few times in the first minute.
    void HookInputPlugin() {
        if (g_plugin || g_pluginScans >= 30 || (g_pluginScans && GetTickCount() - g_pluginScanAt < 2000)) return;
        g_pluginScanAt = GetTickCount(); ++g_pluginScans;
        HMODULE mods[512]; DWORD need = 0;
        if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return;
        for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 512; ++i) {
            char path[MAX_PATH] = {};
            if (!GetModuleFileNameA(mods[i], path, MAX_PATH)) continue;
            const char* file = strrchr(path, '\\'); file = file ? file + 1 : path;
            char low[MAX_PATH] = {};
            for (int c = 0; file[c] && c < MAX_PATH - 1; ++c) low[c] = (char)tolower((unsigned char)file[c]);
            if (!strstr(low, "xtendedinput")) continue;
            g_plugin = mods[i];
            BuildDikTable();
            o_xAsync = (Async_t)PatchImport(g_plugin, "user32", "GetAsyncKeyState", 0, (void*)&hk_xAsync);
            o_xKbState = (KbState_t)PatchImport(g_plugin, "user32", "GetKeyboardState", 0, (void*)&hk_xKbState);
            // by ordinal only where XInputGetState is ordinal 2 (xinput1_3 / 1_4); by name anywhere
            for (const char* dll : { "xinput1_4", "xinput1_3" })
                if (!o_xPad) o_xPad = (XGetState_t)PatchImport(g_plugin, dll, "XInputGetState", 2, (void*)&hk_xPad);
            if (!o_xPad) o_xPad = (XGetState_t)PatchImport(g_plugin, "xinput", "XInputGetState", 0, (void*)&hk_xPad);
            LOG("Input: %s replaces the game's input - hooked its keys %s/%s, pad %s%s", file,
                o_xAsync ? "yes" : "no", o_xKbState ? "yes" : "no", o_xPad ? "yes" : "no",
                g_keyboard ? " (the game's DirectInput keyboard is there too)" : "");
            return;
        }
    }
}

void Input::Tick() {
    TapTick();
    HookInputPlugin();
    if (o_xAsync && !g_keyboard && GetTickCount() != g_kbAt) RefreshKb();   // F8 / the page also when the plugin polls nothing
}

// ---------------------------------------------------------------------------
// FE screens
namespace {
    const char* kScreens[] = {
        "PressStart.fng",
        "MW_LS_Splash.fng",
        "WS_MW_LS_Splash.fng",
        "MW_LS_AttractFMV.fng",
        "WS_MW_LS_AttractFMV.fng",
        "MC_Bootup.fng",
        "MC_Main.fng",
        "MC_ProfileManager.fng",
        "LS_LangSelect.fng",
        "MainMenu.fng",
        "MainMenu_Sub.fng",
        "UI_QRModeOptions.fng",
        "Track_Select.fng",
        "Track_Options.fng",
        "Car_Select.fng",
        "Quick_Race_Brief.fng",
        "Dialog.fng",
        "GenericDialog_MED.fng",
        "GenericDialog_ThreeButton.fng",
        "InGameDialog.fng",
        "EngageEventDialog.fng",
        "GarageMain.fng",
        "MyCarsManager.fng",
        "SafeHouseRaceSheet.fng",
        "SafehouseRaceSheet.fng",
        "RapSheetMain.fng",
        "WorldMapMain.fng",
        "Options.fng",
        "Loading.fng",
        "WS_Loading.fng",
        "PC_Loading.fng",
        "Loading_Tips.fng",
        "loading_boot.fng",
        "FadeScreenNoLoadingBar.fng",
        "Pause_Main.fng",
        "PostRace_Results.fng",
        "InGamePhotoMaster.fng",
        "InGameRivalChallenge.fng",
        "InGameRivalBio.fng",
        "InGameRaceSheet.fng",
        "EngageEventDialog.fng",
        "PostRace_Pursuit.fng",
        "PostRace_MilestoneRewards.fng",
        "InGameBounty.fng",
        "Infractions.fng",
        "HUD_SingleRace.fng",
        "InGameRaceSheet.fng",
        "Pause_Options.fng",
        "Pause_PCDisplayOptions.fng",
        "Options_PC_Controller.fng",
        "SMS_Mailboxes.fng",
        "SMS_MailBoxes.fng",
        "SMS_Message.fng",
        "InGame_MC_Main.fng",
        "InGame_MC_Main_GC.fng",
        "InGameBounty.fng",
        "PerformanceTuning.fng"
    };
    char  g_screens[512] = "";
    DWORD g_lastScreenPoll = 0;
}

static bool IsPushedRaw(const char* package) {
    __try {
        void* fe = *(void**)0x91CADC;
        if (!fe) return false;
        using Fn = bool(__thiscall*)(void*, const char*);
        return ((Fn)0x516B50)(fe, package);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool FEScreens::IsPushed(const char* package) { return IsPushedRaw(package); }

// test command "screens": every "*.fng" name in the exe's data that is pushed right now (finds screens the
// list above doesn't know, e.g. the safe house's rival screens)
std::string FEScreens::ListAll() {
    static std::vector<std::string> names;
    if (names.empty()) {
        auto* base = (const uint8_t*)GetModuleHandleA(nullptr);
        auto* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
        const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
        for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
            if (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
            const char* p = (const char*)base + sec->VirtualAddress;
            const char* end = p + sec->Misc.VirtualSize;
            for (const char* q = p; q + 4 < end; ++q) {
                if (q[0] != '.' || q[1] != 'f' || q[2] != 'n' || q[3] != 'g') continue;
                const char* s = q;
                while (s > p && (isalnum((uint8_t)s[-1]) || s[-1] == '_') && q - s < 48) --s;
                if (q - s >= 3 && (s == p || s[-1] == 0)) {
                    std::string n(s, q + 4);
                    if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
                }
            }
        }
    }
    std::string out;
    for (const std::string& n : names) if (IsPushedRaw(n.c_str())) { if (!out.empty()) out += ", "; out += n; }
    return "pushed: [" + out + "] of " + std::to_string(names.size()) + " known";
}

void FEScreens::Tick() {
    DWORD now = GetTickCount();
    if (now - g_lastScreenPoll < 300) return;
    g_lastScreenPoll = now;
    char buf[512] = "";
    for (const char* s : kScreens) {
        if (IsPushedRaw(s)) {
            if (buf[0]) strcat_s(buf, ", ");
            strcat_s(buf, s);
        }
    }
    if (strcmp(buf, g_screens) != 0) {
        strcpy_s(g_screens, buf);
        LOG("FE screens: [%s]", g_screens);
    }
}

const char* FEScreens::Current() { return g_screens; }

const char* FEScreens::NextCloseableOverlay() {
    int n = 0;
    const char* const* order = FeClose::CloseOrder(&n);
    for (int i = 0; i < n; ++i)
        if (IsPushedRaw(order[i]) && FeClose::ShouldCloseBeforeRemoteMove(order[i])) return order[i];
    for (const char* s : kScreens)
        if (IsPushedRaw(s) && FeClose::ShouldCloseBeforeRemoteMove(s)) return s;
    return nullptr;
}
bool FEScreens::AnyCloseableOverlay() { return NextCloseableOverlay() != nullptr; }
bool FEScreens::InGameMenuOpen() {
    static const char* const kMenus[] = { "Pause_Main.fng", "WorldMapMain.fng", "InGameBounty.fng",
                                          "InGameRaceSheet.fng", "InGamePhotoMaster.fng" };
    if (AnyCloseableOverlay()) return true;
    for (const char* m : kMenus) if (IsPushed(m)) return true;
    return false;
}

// ---------------------------------------------------------------------------
namespace {
    enum class AS { Off, WaitFrontEnd, Pressing, Done, GaveUp };
    AS       g_as = AS::WaitFrontEnd;
    DWORD    g_feSince = 0, g_lastPress = 0;
    int      g_presses = 0;
    char     g_status[96] = "waiting for menu";

    // Parsed [AutoStart] Sequence. Steps:
    //   ENTER LEFT RIGHT UP DOWN ESC  - press that key (one per IntervalMs)
    //   WAIT                          - do nothing for one interval
    //   @Name.fng                     - wait until that front-end screen is open (max 30 s), then let it
    //                                   settle ~0.8 s before the next key
    struct Step { unsigned char key; char screen[48]; char name[48]; };
    Step g_steps[48];
    int  g_seqLen = -1;
    DWORD g_stepSince = 0;          // when we started waiting on the current @screen step
    DWORD g_screenSeenAt = 0;       // when the awaited screen appeared
    int   g_retries = 0;            // re-presses of the previous key while waiting for a screen

    void ParseSequence() {
        g_seqLen = 0;
        char buf[1024];
        // Target: freeroam = the configured Sequence; safehouse = stop on the "Resume Free Roam" screen;
        // race = the Quick Race test.
        const char* seq = g_cfg.autoStartSequence.c_str();
        if (!_stricmp(g_cfg.autoStartTarget.c_str(), "safehouse"))
            seq = "@WS_MW_LS_Splash.fng,ENTER,@MC_Main.fng,ENTER,@MainMenu.fng,ENTER,@MainMenu_Sub.fng,ENTER";
        else if (!_stricmp(g_cfg.autoStartTarget.c_str(), "race"))
            seq = "@WS_MW_LS_Splash.fng,ENTER,@MC_Main.fng,ENTER,@MainMenu.fng,RIGHT,RIGHT,ENTER,@MainMenu_Sub.fng,RIGHT,ENTER,WAIT,ENTER,@Track_Select.fng,ENTER,@Track_Options.fng,LEFT,DOWN,DOWN,LEFT,LEFT,ENTER,@Car_Select.fng,ENTER,@Dialog.fng,ENTER";
        strncpy_s(buf, seq, _TRUNCATE);
        char* ctx = nullptr;
        for (char* tok = strtok_s(buf, " ,;", &ctx); tok && g_seqLen < 48; tok = strtok_s(nullptr, " ,;", &ctx)) {
            Step st{};
            if (tok[0] == '@') {
                strncpy_s(st.screen, tok + 1, _TRUNCATE);
                strncpy_s(st.name, tok, _TRUNCATE);
                g_steps[g_seqLen++] = st;
                continue;
            }
            struct { const char* n; unsigned char k; } keys[] = {
                {"ENTER", DIK_RETURN}, {"LEFT", DIK_LEFT}, {"RIGHT", DIK_RIGHT}, {"UP", DIK_UP},
                {"DOWN", DIK_DOWN}, {"ESC", DIK_ESCAPE}, {"WAIT", 0} };
            bool ok = false;
            for (auto& k : keys) if (!_stricmp(tok, k.n)) { st.key = k.k; strcpy_s(st.name, k.n); ok = true; break; }
            if (ok) g_steps[g_seqLen++] = st;
            else LOG("AutoStart: unknown step '%s' ignored", tok);
        }
        LOG("AutoStart: sequence has %d steps (%s)", g_seqLen, g_cfg.autoStartSequence.c_str());
    }
}

// A sequence step's screen: the title screen is WS_MW_LS_Splash.fng with a widescreen fix and
// MW_LS_Splash.fng in the plain game - a step for either matches both.
static bool StepScreenOpen(const char* screen) {
    if (FEScreens::IsPushed(screen)) return true;
    if (!_stricmp(screen, "WS_MW_LS_Splash.fng")) return FEScreens::IsPushed("MW_LS_Splash.fng");
    if (!_stricmp(screen, "MW_LS_Splash.fng")) return FEScreens::IsPushed("WS_MW_LS_Splash.fng");
    return false;
}

#ifdef MWT_DEVTOOLS
void AutoStart::Tick(int flow) {
    if (!g_cfg.autoStart) { g_as = AS::Off; strcpy_s(g_status, "off"); return; }
    if (g_as == AS::Done || g_as == AS::GaveUp || g_as == AS::Off) return;

    // A human pressing Esc cancels it, so it never fights a person in the menus.
    // Only Esc, and only while the game window is focused (Esc typed in another app doesn't count).
    if (g_presses > 0 && !Together::IsOpen() && Input::KeyDown(VK_ESCAPE)) {
        g_as = AS::GaveUp; strcpy_s(g_status, "cancelled (Esc)"); LOG("AutoStart: cancelled by Esc"); return;
    }

    DWORD now = GetTickCount();
    if (flow == 3) {
        if (!g_feSince) g_feSince = now;
        if (g_as == AS::WaitFrontEnd && now - g_feSince > (DWORD)g_cfg.autoStartDelayMs) g_as = AS::Pressing;
        if (g_as != AS::Pressing || Input::Busy()) return;
        if (g_seqLen < 0) ParseSequence();
        if (g_presses >= g_seqLen) {
            if (!_stricmp(g_cfg.autoStartTarget.c_str(), "safehouse")) {
                g_as = AS::Done;
                strcpy_s(g_status, "done - at the Safe House");
                LOG("AutoStart: reached the Safe House (target safehouse)");
                return;
            }
            if (now - g_lastPress < 6000) { strcpy_s(g_status, "sequence done, waiting for loading"); return; }
            // Still in the menus: retry the tail from the key that opened the last awaited screen
            // (e.g. a dialog answered "No" because a key was swallowed), up to 3 times.
            static int tailRetries = 0;
            int lastScreen = -1;
            for (int j = g_seqLen - 1; j >= 0; --j) if (g_steps[j].screen[0]) { lastScreen = j; break; }
            if (lastScreen > 0 && g_steps[lastScreen - 1].key && tailRetries < 3) {
                ++tailRetries;
                g_presses = lastScreen - 1;
                g_stepSince = g_screenSeenAt = 0;
                g_retries = 0;
                g_lastPress = now - (DWORD)g_cfg.autoStartIntervalMs;
                LOG("AutoStart: still in the menus - retrying from step %d (%d/3)", g_presses + 1, tailRetries);
                return;
            }
            g_as = AS::GaveUp;
            strcpy_s(g_status, "sequence finished, still in menu - continue manually");
            LOG("AutoStart: sequence finished but game is still in the front end");
            return;
        }
        Step& st = g_steps[g_presses];

        if (st.screen[0]) {
            // wait for a screen
            if (!g_stepSince) g_stepSince = now;
            // Already further along (a screen was skipped, or retries advanced the menus)? Jump ahead to
            // the latest later step whose screen is open.
            for (int j = g_seqLen - 1; j > g_presses; --j) {
                if (g_steps[j].screen[0] && StepScreenOpen(g_steps[j].screen)) {
                    LOG("AutoStart: %s already open - skipping ahead from step %d to %d", g_steps[j].screen, g_presses + 1, j + 1);
                    g_presses = j;
                    g_stepSince = g_screenSeenAt = 0;
                    g_retries = 0;
                    return;
                }
            }
            if (StepScreenOpen(st.screen)) {
                if (!g_screenSeenAt) g_screenSeenAt = now;
                if (now - g_screenSeenAt < 1500) return;         // let it finish animating in (dialogs ignore early keys)
                LOG("AutoStart: step %d/%d %s reached", g_presses + 1, g_seqLen, st.name);
                ++g_presses;
                g_stepSince = g_screenSeenAt = 0;
                g_retries = 0;
                g_lastPress = now - (DWORD)g_cfg.autoStartIntervalMs; // next key right away
                return;
            }
            g_screenSeenAt = 0;
            // The previous key may have been swallowed (e.g. "Press START" ignores input until its intro
            // animation ends): re-press it every 3 s while the expected screen hasn't appeared.
            if (g_presses > 0 && g_steps[g_presses - 1].key && now - g_lastPress > 3000 && g_retries < 8) {
                if (Input::Tap(g_steps[g_presses - 1].key)) {
                    g_lastPress = now;
                    ++g_retries;
                    LOG("AutoStart: %s not open yet - pressing %s again (%d)", st.screen, g_steps[g_presses - 1].name, g_retries);
                }
            }
            if (now - g_stepSince > 30000) {
                g_as = AS::GaveUp;
                sprintf_s(g_status, "gave up waiting for %s", st.screen);
                LOG("AutoStart: %s (open screens: %s)", g_status, FEScreens::Current());
                return;
            }
            sprintf_s(g_status, "step %d/%d: waiting for %s", g_presses + 1, g_seqLen, st.screen);
            return;
        }

        if (now - g_lastPress < (DWORD)g_cfg.autoStartIntervalMs) return;
        if (st.key && !Input::Tap(st.key)) {
            strcpy_s(g_status, "paused - click the game window");
            return;                       // game not focused: wait, don't advance
        }
        g_lastPress = now;
        ++g_presses;
        sprintf_s(g_status, "step %d/%d: %s", g_presses, g_seqLen, st.name);
        LOG("AutoStart: step %d/%d %s (screens: %s)", g_presses, g_seqLen, st.name, FEScreens::Current());
    } else if (flow == 4 || flow == 5 || flow == 6) {
        if (g_presses > 0 || g_feSince) {
            g_as = AS::Done;
            sprintf_s(g_status, "done (%d steps)", g_presses);
            LOG("AutoStart: game is loading/in game after %d steps - done", g_presses);
        }
    }
}

#else
void AutoStart::Tick(int) {}
#endif

const char* AutoStart::Status() { return g_status; }


// ---------------------------------------------------------------------------
// Macro: ad-hoc key sequences in any game state
namespace {
    struct MStep { unsigned char key; char screen[48]; };
    MStep g_mSteps[16];
    int   g_mLen = 0, g_mPos = 0;
    DWORD g_mStart = 0, g_mTimeout = 0, g_mLast = 0, g_mSeen = 0;
}

#ifdef MWT_DEVTOOLS
void Macro::Run(const char* sequence, int timeoutMs) {
    g_mLen = g_mPos = 0;
    char buf[256];
    strncpy_s(buf, sequence, _TRUNCATE);
    char* ctx = nullptr;
    for (char* tok = strtok_s(buf, " ,;", &ctx); tok && g_mLen < 16; tok = strtok_s(nullptr, " ,;", &ctx)) {
        MStep st{};
        if (tok[0] == '@') strncpy_s(st.screen, tok + 1, _TRUNCATE);
        else if (!_stricmp(tok, "ENTER")) st.key = DIK_RETURN;
        else if (!_stricmp(tok, "LEFT")) st.key = DIK_LEFT;
        else if (!_stricmp(tok, "RIGHT")) st.key = DIK_RIGHT;
        else if (!_stricmp(tok, "UP")) st.key = DIK_UP;
        else if (!_stricmp(tok, "DOWN")) st.key = DIK_DOWN;
        else if (!_stricmp(tok, "ESC")) st.key = DIK_ESCAPE;
        else continue;
        g_mSteps[g_mLen++] = st;
    }
    g_mStart = GetTickCount();
    g_mTimeout = (DWORD)timeoutMs;
    g_mSeen = 0;
    LOG("Macro: started (%s), %d steps", sequence, g_mLen);
}

bool Macro::Active() { return g_mPos < g_mLen; }

void Macro::Tick() {
    if (g_mPos >= g_mLen) return;
    DWORD now = GetTickCount();
    if (now - g_mStart > g_mTimeout) { LOG("Macro: timed out at step %d", g_mPos + 1); g_mPos = g_mLen = 0; return; }
    if (Input::Busy()) return;
    MStep& st = g_mSteps[g_mPos];
    if (st.screen[0]) {
        if (!FEScreens::IsPushed(st.screen)) { g_mSeen = 0; return; }
        if (!g_mSeen) g_mSeen = now;
        if (now - g_mSeen < 600) return;        // let the dialog finish appearing
        LOG("Macro: %s is open", st.screen);
        ++g_mPos; g_mLast = 0;
        return;
    }
    if (now - g_mLast < 500) return;
    if (!Input::Tap(st.key)) return;            // game not focused: wait
    g_mLast = now;
    ++g_mPos;
    if (g_mPos >= g_mLen) LOG("Macro: done");
}
#else
void Macro::Run(const char*, int) {}
bool Macro::Active() { return false; }
void Macro::Tick() {}
#endif
