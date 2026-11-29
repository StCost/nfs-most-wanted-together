#pragma once
// Copies of the game's own FEng groups (speed.exe 1.3), made silent twins of the original: the steps
// peerbar.inl explains in full (FEGroup::Clone, then what its copy constructor leaves out).
// Call under __try: the objects are the game's.
#include <cstdint>
#include <cstring>
#include "mem.h"

namespace FECopy {
    inline uint8_t* B(void* o) { return (uint8_t*)o; }
    inline int Type(void* o) { return *(int*)(B(o) + 0x18); }           // 1 image, 2 string, 5 group
    inline uint32_t Hash(void* o) { return *(uint32_t*)(B(o) + 0x10); }
    inline uint8_t* Data(void* o) { return *(uint8_t**)(B(o) + 0x2C); }
    inline void* Next(void* o) { return *(void**)(B(o) + 4); }
    inline void* FirstChild(void* grp) { return *(void**)(B(grp) + 0x64); }
    inline int ChildCount(void* grp) { return *(int*)(B(grp) + 0x60); }
    inline bool Sane(void* o, size_t len = 0x68) { return (uintptr_t)o >= 0x10000 && Mem::IsReadable(o, len); }

    constexpr uintptr_t kFEGroupVtbl = 0x8A2E24, kFEGroupClone = 0x5C49C0;

    inline void* FindPackage(void* fe, const char* name) {
        return ((void*(__thiscall*)(void*, const char*))0x516AF0)(fe, name);          // cFEng::FindPackage
    }
    inline void* FindByHash(void* pkg, uint32_t hash) {
        return ((void*(__thiscall*)(void*, uint32_t))0x5B8550)(pkg, hash);             // FEPackage::FindObjectByHash
    }
    inline void* TopLevel(void* pkg) { return *(void**)(B(pkg) + 0x4C); }
    inline bool InList(void* first, void* what) {
        int n = 0;
        for (void* o = first; o && n < 600; o = Next(o), ++n) if (o == what) return true;
        return false;
    }
    // `what` is in the group's children (no parent: the package's own list)
    inline bool IsChild(void* pkg, void* parent, void* what) {
        return InList(parent ? FirstChild(parent) : TopLevel(pkg), what);
    }
    // the group that holds `what` (found = true, *parent null when it is in the package's own list)
    inline bool FindParent(void* first, void* holder, void* what, void** parent, int depth) {
        int n = 0;
        for (void* o = first; o && n < 600; o = Next(o), ++n) {
            if (!Sane(o)) return false;
            if (o == what) { *parent = holder; return true; }
            if (Type(o) == 5 && depth < 10 && FindParent(FirstChild(o), o, what, parent, depth + 1)) return true;
        }
        return false;
    }
    // the two trees have the same shape and sane data blocks (nothing is written)
    inline bool SameShape(void* a, void* b, int depth, int* count) {
        if (!Sane(a) || !Sane(b) || Type(a) != Type(b)) return false;
        uint32_t sa = *(uint32_t*)(B(a) + 0x30), sb = *(uint32_t*)(B(b) + 0x30);
        if (sa != sb || sa < 0x44 || sa > 0x400 || !Sane(Data(a), sa) || !Sane(Data(b), sb)) return false;
        if (++*count > 400) return false;
        if (Type(a) != 5) return true;
        if (depth > 8 || ChildCount(a) != ChildCount(b)) return false;
        void* ca = FirstChild(a); void* cb = FirstChild(b);
        for (int i = 0, n = ChildCount(a); i < n; ++i, ca = Next(ca), cb = Next(cb))
            if (!ca || !cb || !SameShape(ca, cb, depth + 1, count)) return false;
        return true;
    }
    inline void Dirty(void* o) { *(uint32_t*)(B(o) + 0x1C) |= 0x400000; }
    // the copy: its data, no cached render object, found by nobody, its messages and script events gone
    inline void Finish(void* orig, void* copy) {
        memcpy(Data(copy), Data(orig), *(uint32_t*)(B(orig) + 0x30));
        *(void**)(B(copy) + 0x58) = nullptr;
        *(uint32_t*)(B(copy) + 0x10) = 0;
        int n = 0;
        for (void* r = *(void**)(B(copy) + 0x3C); r && n < 64 && Sane(r, 0x18); r = Next(r), ++n)
            *(uint32_t*)(B(r) + 0x0C) = 0xDEAD0000u + n;
        n = 0;
        for (void* s = *(void**)(B(copy) + 0x4C); s && n < 64 && Sane(s, 0x34); s = Next(s), ++n)
            if (*(int*)(B(s) + 0x24)) ((void(__thiscall*)(void*, int))0x5B5350)(B(s) + 0x24, 0);   // FEEventList::SetCount(0)
        Dirty(copy);
        if (Type(orig) != 5) return;
        void* co = FirstChild(orig); void* cc = FirstChild(copy);
        for (int i = 0, c = ChildCount(orig); i < c && co && cc; ++i, co = Next(co), cc = Next(cc)) Finish(co, cc);
    }
    // a plain FEGroup's clone (null if it isn't one or out of memory)
    inline void* CloneGroup(void* grp) {
        void** vt = *(void***)grp;
        if ((uintptr_t)vt != kFEGroupVtbl || (uintptr_t)vt[1] != kFEGroupClone) return nullptr;
        return ((void*(__thiscall*)(void*, bool))vt[1])(grp, false);
    }
    inline void AddTopLevel(void* pkg, void* obj) {
        ((void(__thiscall*)(void*, void*))0x50DB90)(pkg, obj);                          // FEPackage::AddObject
    }
    // next to the original: in its group, or the package's own list
    inline void AddTo(void* pkg, void* parent, void* obj) {
        if (parent) ((void(__thiscall*)(void*, void*))0x5B5420)(parent, obj);           // FEGroup::AddObject
        else AddTopLevel(pkg, obj);
    }
    // moves the object and the position track of each of its scripts (FEObject::SetPosition, relative)
    inline void MoveBy(void* o, float dx, float dy) {
        float v[3] = { dx, dy, 0.f };
        ((void(__thiscall*)(void*, const float*, bool))0x5B8190)(o, v, true);
    }
    // the first object of a type in a group's tree, or the one with this hash in the original's matching spot
    inline void* FindTwin(void* orig, void* copy, uint32_t hash) {
        if (Hash(orig) == hash) return copy;
        if (Type(orig) != 5) return nullptr;
        void* co = FirstChild(orig); void* cc = FirstChild(copy);
        for (int i = 0, c = ChildCount(orig); i < c && co && cc; ++i, co = Next(co), cc = Next(cc))
            if (void* t = FindTwin(co, cc, hash)) return t;
        return nullptr;
    }
    inline void SetVisible(void* o, bool on) {
        if (on) ((void(__cdecl*)(void*))0x514CC0)(o);                                   // FEngSetVisible
        else ((void(__cdecl*)(void*))0x514C70)(o);                                      // FEngSetInvisible
    }
    // FEngSetVisible shows every child: the ones the original keeps hidden (+0x1C bit 0) are hidden in the copy again
    inline void MatchHidden(void* orig, void* copy, int depth = 0) {
        if (Type(orig) != 5 || depth > 8) return;
        void* co = FirstChild(orig); void* cc = FirstChild(copy);
        for (int i = 0, c = ChildCount(orig); i < c && co && cc && i < 64; ++i, co = Next(co), cc = Next(cc)) {
            uint32_t& f = *(uint32_t*)(B(cc) + 0x1C);
            bool hide = (*(uint32_t*)(B(co) + 0x1C) & 1) != 0;
            uint32_t want = hide ? (f | 0x2400001) : f;
            if (f != want) f = want;
            MatchHidden(co, cc, depth + 1);
        }
    }
    inline int PrintfString(void* str, const char* text) {
        return ((int(__cdecl*)(void*, const char*, ...))0x515D70)(str, "%s", text);    // FEPrintf(FEString*, fmt, ...)
    }
}
