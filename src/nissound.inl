// ---------------------------------------------------------------------------
// Race restart crash: the restart queues the race intro's "button through" sound (0x641840 ->
// EAXSound::QueueNISButtonThrough 0x4B8C80), which asks EAXSound::GetSFXBase_Object(0x40000050) for the
// cutscene stream and calls SFXObj_NISStream::QueueNISStream 0x4E7D30 on it without a null check (thiscall,
// bool (uint, int, bool, bool), ret 0x10). With that stream object missing (seen on every restart in the
// two-game tests) it wrote to [0 + 0x28]: both games crashed. With no object there is no sound to queue.
// ---------------------------------------------------------------------------
namespace {
    constexpr uintptr_t QueueNisStreamFn = 0x4E7D30, QueueNisStreamCall1 = 0x4B8CC1, QueueNisStreamCall2 = 0x4B8CDC;
    bool __fastcall hk_QueueNisStream(void* self, void*, uint32_t a, int b, bool c, bool d) {
        if (!self) {
            static unsigned skipped = 0;   // counted: a growing number means the intro sound keeps missing
            ++skipped;
            if (skipped <= 3 || (skipped & (skipped - 1)) == 0)
                LOG("Sound: no cutscene sound stream for the race intro sound - skipped (the game would crash), %u so far", skipped);
            return false;
        }
        return ((bool(__thiscall*)(void*, uint32_t, int, bool, bool))QueueNisStreamFn)(self, a, b, c, d);
    }
}
static bool InstallNisSoundGuard() {
    bool a = PatchCallChecked(QueueNisStreamCall1, QueueNisStreamFn, (void*)&hk_QueueNisStream);
    bool b = PatchCallChecked(QueueNisStreamCall2, QueueNisStreamFn, (void*)&hk_QueueNisStream);
    LOG("Sound: race intro sound guard %s/%s", a ? "ok" : "FAIL", b ? "ok" : "FAIL");
    return a && b;
}
