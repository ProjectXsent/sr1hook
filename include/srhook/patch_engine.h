#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>

namespace srhook {

// memcpy replacement so the DLL needs no C runtime (only kernel32/user32), like the original.
inline void CopyBytes(void* dst, const void* src, size_t n)
{
    volatile unsigned char* d = static_cast<volatile unsigned char*>(dst);
    const volatile unsigned char* s = static_cast<const volatile unsigned char*>(src);
    while (n--) *d++ = *s++;
}

// VirtualProtect(PAGE_EXECUTE_READWRITE) + memcpy. The old protection is NOT restored (as in the original).
bool WriteMemory(uintptr_t dst, const void* src, size_t size);

template <typename T>
inline bool WriteValue(uintptr_t dst, const T& value) { return WriteMemory(dst, &value, sizeof(T)); }

enum class PatchKind : uint32_t {
    Dword = 0, // *(uint32_t*)address = value
    Rel32 = 1, // address is an E8/E9 opcode; its rel32 operand (address+1) is retargeted to `value`
};

// 16-byte entries in the original (address, value, kind, backup).
struct PointerPatch {
    uintptr_t address;
    uintptr_t value;
    PatchKind kind;
    uint32_t  original; // filled with the bytes that were overwritten
};

// 32-byte entries in the original (address, bytes[8], size, backup[8]).
struct BytePatch {
    uintptr_t address;
    uint8_t   bytes[8];
    uint32_t  size;      // 1..8
    uint8_t   original[8];
};

void ApplyPointerPatches(PointerPatch* patches, size_t count);
void ApplyBytePatches(BytePatch* patches, size_t count);

} // namespace srhook
