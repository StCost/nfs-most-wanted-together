// [Race] FreeDragSteering: drag races without the lanes. AIVehicleHuman::IsDragSteering (0x407FF0) says
// when the AI steers our car down its lane (past launch speed; ChangeDragLanes 0x408060 and
// IsPlayerSteering 0x435240 follow it). Option on: it always answers false ("xor al, al; ret"), so the
// player steers; off: the original bytes. Only our own car uses it; a hard crash still wrecks the car.
#include "dragsteerutil.h"

namespace DragSteer {
    constexpr uintptr_t IsDragSteeringFn = 0x407FF0;
    const uint8_t kOrig[3] = { 0x56, 0x57, 0x8B };      // push esi; push edi; mov edi, ecx (first byte)
    const uint8_t kFree[3] = { 0x32, 0xC0, 0xC3 };      // xor al, al; ret
    int g_state = DragSteerUtil::Unknown;
}

// Drag handling: with free steering on, our own car keeps the game's normal handling in drag races. The
// physics read a copy of the driver style that Chassis::ComputeState (0x69D4D0) takes from the vehicle each
// frame (call GetDriverStyle at 0x69D7A3, stored at state +0xC8). Drag (1) there means 3x side grip, 1.1x
// traction, 1.5x downforce, a 0.1 yaw limit and 1.6x counter-yaw (Chassis / SuspensionRacer). The hook gives
// our car "racing" (0) in that copy only: manual shifting, engine heat and blow, perfect shift and launch read
// the vehicle's own style or the drag engine, and stay. Other cars (the AI's lane racers) keep drag handling.
namespace DragSteer {
    constexpr uintptr_t StyleCopyAt = 0x69D7A3;
    constexpr uintptr_t StyleCopyBack = 0x69D7AD;
    const uint8_t kStyleOrig[10] = { 0xFF, 0x52, 0x30, 0x66, 0x89, 0x86, 0xC8, 0x00, 0x00, 0x00 };   // call [edx+30h]; mov [esi+0C8h],ax
    bool g_handlingHooked = false, g_handlingTried = false;
    bool g_testDragHandling = false;   // test: "draghandling off" - our car gets the drag handling again (as 1.10.10)
    DWORD g_kickAt = 0; int g_kickLogs = 0;   // test: "yawkick" - how fast a spin dies out

    int __stdcall StyleForPhysics(void* iv, int style) {
        if (style != DragSteerUtil::kDriverStyleDrag || g_state != DragSteerUtil::Free || g_testDragHandling) return style;
        __try { return DragSteerUtil::PhysicsStyle(style, true, iv && DriverClass(iv) == 0 /*DRIVER_HUMAN*/); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return style; }
    }
    __declspec(naked) void hk_StyleCopy() {
        __asm {
            call dword ptr [edx + 0x30]     ; the replaced GetDriverStyle (ecx = the vehicle)
            pushad
            push eax
            push dword ptr [ebx + 0x48]     ; the vehicle
            call StyleForPhysics
            mov [esp + 0x1C], eax           ; eax after popad
            popad
            mov word ptr [esi + 0xC8], ax   ; the replaced store
            push StyleCopyBack
            ret
        }
    }
    // patched once, while no physics run (out of the world): a jump over the call and the store
    void InstallHandling() {
        if (g_handlingTried) return;
        g_handlingTried = true;
        uint8_t bytes[10] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90 };
        int32_t rel = (int32_t)((uintptr_t)&hk_StyleCopy - (StyleCopyAt + 5));
        memcpy(bytes + 1, &rel, 4);
        g_handlingHooked = Mem::PatchBytes(StyleCopyAt, kStyleOrig, bytes, 10);
        LOG("Race: drag handling hook %s", g_handlingHooked ? "installed (free steering keeps our normal handling)" : "NOT installed (game code differs)");
    }
}

// test: "yawkick" - our car is given a spin of 1.5 rad/s; its spin 0.3 s and 0.8 s later goes to the log (the drag
// handling's 0.1 yaw limit and 1.6x counter-yaw stop it at once, the normal handling lets it turn)
static void YawKickTickSafe() {
    using namespace DragSteer;
    __try {
        void* rb = RigidBodyOf(LocalVehicle());
        if (!rb) { g_kickAt = 0; return; }
        DWORD el = GetTickCount() - g_kickAt;
        if ((g_kickLogs == 0 && el >= 300) || (g_kickLogs == 1 && el >= 800)) {
            const float* w = RB_GetVec(rb, RB_GetAngularVelocity);
            const float* v = RB_GetVec(rb, RB_GetLinearVelocity);
            LOG("Race: yaw kick - %u ms after: spin %.2f rad/s, speed %.0f km/h (handling %s)", el, w[1],
                sqrtf(v[0] * v[0] + v[2] * v[2]) * 3.6f, g_testDragHandling ? "DRAG (as 1.10.10)" : "normal for our car");
            if (++g_kickLogs == 2) g_kickAt = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_kickAt = 0; }
}
static const char* YawKickSafe() {
    using namespace DragSteer;
    __try {
        void* rb = RigidBodyOf(LocalVehicle());
        if (!rb) return "no car";
        const float* w = RB_GetVec(rb, RB_GetAngularVelocity);
        float nw[3] = { w[0], 1.5f, w[2] };
        RB_SetVec(rb, RB_SetAngularVelocity, nw);
        g_kickAt = GetTickCount(); if (!g_kickAt) g_kickAt = 1; g_kickLogs = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
    return "spin 1.5 rad/s given - the log says how it dies out";
}
std::string Game::DebugDragHandling(const char* a) {
    using namespace DragSteer;
    std::string s = a ? a : "";
    if (s == "off" || s == "on") { g_testDragHandling = s == "off"; return s == "off" ? "our car: drag handling (as 1.10.10)" : "our car: normal handling in drag races"; }
    if (s == "kick") return YawKickSafe();
    return "draghandling on|off|kick";
}

void Game::DragSteerTick() {
    using namespace DragSteer;
    if (DEV_ON(g_kickAt)) YawKickTickSafe();
    static uint32_t nextLook = 0;
    if (!Tick::Every(GetTickCount(), nextLook, 250)) return;
    if (!g_handlingTried && GameFlowState() != 6) InstallHandling();
    bool want = g_cfg.freeDragSteering;
    bool inRace = GameFlowState() == 6 && CurrentParms();
    if (!DragSteerUtil::ShouldPatch(g_state, want, inRace)) {
        if (g_state == DragSteerUtil::Unknown && !want && !inRace) g_state = DragSteerUtil::Lanes;
        return;
    }
    bool ok = want ? Mem::PatchBytes(IsDragSteeringFn, kOrig, kFree, 3) : Mem::PatchBytes(IsDragSteeringFn, kFree, kOrig, 3);
    g_state = DragSteerUtil::After(g_state, want, ok);
    LOG("Race: drag races %s", !ok ? "- steering patch NOT applied (game code differs)" : want ? "steer freely (no lanes)" : "use the game's lanes");
}
