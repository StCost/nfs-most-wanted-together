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

void Game::DragSteerTick() {
    using namespace DragSteer;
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
