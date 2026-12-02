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

// ---------------------------------------------------------------------------
// Police radio crash (1.10.8, both players rammed a cop): Speech::StrategyFlow::CallToPos 0x70D750 takes its
// car from [flow+0xDC]; when that is null but [flow+0x130] is set it still calls through it (0x70D791 mov eax,
// [ecx] with ecx 0 - right after the cars in the chase were evicted for room). With no car there is nothing to
// call out: the null case returns as the "nothing set" case does (0x70D783: jmp 0x70D87A, the function's end).
// ---------------------------------------------------------------------------
static bool InstallSpeechCallGuard() {
    const uint8_t expect[5] = { 0x8B, 0x87, 0x30, 0x01, 0x00 };   // mov eax, [edi+0x130] (first 5 bytes)
    const uint8_t jmp[5] = { 0xE9, 0xF2, 0x00, 0x00, 0x00 };      // jmp 0x70D87A
    bool ok = Mem::PatchBytes(0x70D783, expect, jmp, 5);
    LOG("Sound: police radio call-out guard %s", ok ? "ok" : "FAIL");
    return ok;
}
