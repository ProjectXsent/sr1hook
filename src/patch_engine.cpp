#include "srhook/patch_engine.h"

namespace srhook {

bool WriteMemory(uintptr_t dst, const void* src, size_t size)
{
    void* p = reinterpret_cast<void*>(dst);
    DWORD old = 0;
    if (!VirtualProtect(p, size, PAGE_EXECUTE_READWRITE, &old))
        return false;
    CopyBytes(p, src, size);
    return true;
}

void ApplyPointerPatches(PointerPatch* patches, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        PointerPatch& p = patches[i];
        uintptr_t target = p.address;
        uint32_t  value  = static_cast<uint32_t>(p.value);

        if (p.kind == PatchKind::Rel32) {
            target += 1;                                   // skip the E8/E9 opcode
            value = static_cast<uint32_t>(p.value - target - 4);
        }

        DWORD old = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(target), 4, PAGE_EXECUTE_READWRITE, &old))
            continue;
        CopyBytes(&p.original, reinterpret_cast<void*>(target), 4); // backup
        CopyBytes(reinterpret_cast<void*>(target), &value, 4);
    }
}

void ApplyBytePatches(BytePatch* patches, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        BytePatch& p = patches[i];
        if (p.size == 0 || p.size > sizeof(p.bytes))
            continue;
        void* dst = reinterpret_cast<void*>(p.address);
        DWORD old = 0;
        if (!VirtualProtect(dst, p.size, PAGE_EXECUTE_READWRITE, &old))
            continue;
        CopyBytes(p.original, dst, p.size);              // backup
        CopyBytes(dst, p.bytes, p.size);
    }
}

} // namespace srhook
