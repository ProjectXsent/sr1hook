// Machine-code thunks used by the widescreen patches (see widescreen.cpp). They are copies of the
// small routines SR1Patch.dll installs into kain2.exe, written in Intel syntax. Each one replaces
// (or wraps) a few instructions of the game, so register usage matters: every thunk clobbers
// exactly what the replaced instructions clobbered.
//
// Globals (defined in widescreen.cpp):
//   sr_half = virtual half screen width in 512-wide PSX units (256 at 4:3)
//   sr_w43  = height * 4 / 3 in pixels
//   sr_a08  = 2048 * (W / w43 - 1)
//   sr_a0c  = 160  * (W / w43 - 1)

#if defined(_MSC_VER)
// ---- MSVC (x86): naked functions with inline assembly -------------------------------------
// Same code as the GCC block below. Inline asm resolves the extern "C" globals by name.

extern "C" __declspec(naked) void sr_thunkE()
{
    __asm {
        mov eax, dword ptr [sr_half]
        sub ax, 0x100
        sub word ptr [esi], ax
        add word ptr [esi + 4], ax
        mov eax, 1
        ret
    }
}

extern "C" __declspec(naked) void sr_thunkF()
{
    __asm {
        mov eax, dword ptr [sr_half]
        sub ax, 0x100
        neg eax
        cmp word ptr [esi], ax
        jge skip
        mov word ptr [esi], ax
    skip:
        ret
    }
}

extern "C" __declspec(naked) void sr_thunkA()
{
    __asm {
        movsx edx, word ptr [eax]
        add edx, ecx
        sub edx, dword ptr [sr_a08]
        ret
    }
}

extern "C" __declspec(naked) void sr_thunkB()
{
    __asm {
        // NB: MSVC's inline assembler can treat a bare `[constant]` as an immediate, so absolute
        // game addresses always go through a register. ECX is free here (popped below).
        mov ecx, 0xC409D4
        imul eax, dword ptr [ecx]
        cdq
        idiv dword ptr [sr_w43]
        pop ecx
        push 0x4F5BB0
        jmp ecx
    }
}

extern "C" __declspec(naked) void sr_thunkC()
{
    __asm {
        mov ecx, dword ptr [esp + 4]
        mov eax, 0x507F00
        mov eax, dword ptr [eax]
        mov dword ptr [ecx], eax
        mov eax, dword ptr [sr_half]
        add eax, -0x100
        add word ptr [ecx], ax
        ret
    }
}

extern "C" __declspec(naked) void sr_thunkD()
{
    __asm {
        // MSVC's inline assembler rejects `sub/add dword ptr [imm], reg`, so go through ECX
        // (saved/restored: the original callee may rely on it).
        push ecx
        mov eax, dword ptr [sr_a0c]
        mov ecx, 0xC64600
        sub dword ptr [ecx], eax
        add dword ptr [ecx + 4], eax
        pop ecx
        mov eax, 0x481480
        jmp eax
    }
}

#else  // GCC / MinGW

asm(R"(
.text
.intel_syntax noprefix

# Replaces `mov eax, 1` at 0x4D5A07 (clip rectangle: ESI -> {x1, y1, x2, y2} words).
# Widens the full-screen rectangle by (half - 256) on both sides.
_sr_thunkE:
    mov eax, dword ptr [_sr_half]
    sub ax, 0x100
    sub word ptr [esi], ax
    add word ptr [esi + 4], ax
    mov eax, 1
    ret

# Replaces `jge +3 ; mov [esi], cx` at 0x4D5A17: clamp x1 to -(half - 256) instead of 0.
_sr_thunkF:
    mov eax, dword ptr [_sr_half]
    sub ax, 0x100
    neg eax
    cmp word ptr [esi], ax
    jge 1f
    mov word ptr [esi], ax
1:  ret

# Replaces `movsx edx, word [eax] ; add edx, ecx` at 0x46BB5C (model translation X).
# SR1Patch's version drops the `add edx, ecx`; it is kept here so the original offset still applies.
_sr_thunkA:
    movsx edx, word ptr [eax]
    add edx, ecx
    sub edx, dword ptr [_sr_a08]
    ret

# Replaces `push 0x4F5BB0` at 0x47E359: scale EAX (a width) by W / w43, then do the push.
_sr_thunkB:
    imul eax, dword ptr ds:[0xC409D4]
    cdq
    idiv dword ptr [_sr_w43]
    pop ecx
    push 0x4F5BB0
    jmp ecx

# Replaces the callee 0x42D740 (void f(short* xy): *xy = default screen centre) at six call sites:
# the same, but the centre X is moved right by (half - 256).
_sr_thunkC:
    mov ecx, dword ptr [esp + 4]
    mov eax, dword ptr ds:[0x507F00]
    mov dword ptr [ecx], eax
    mov eax, dword ptr [_sr_half]
    add eax, -0x100
    add word ptr [ecx], ax
    ret

# Replaces the callee 0x481480 at 0x4818C6: widen the 0..320 bounds, then run the original.
_sr_thunkD:
    mov eax, dword ptr [_sr_a0c]
    sub dword ptr ds:[0xC64600], eax
    mov eax, dword ptr [_sr_a0c]
    add dword ptr ds:[0xC64604], eax
    mov eax, 0x481480
    jmp eax

.att_syntax prefix
)");

#endif // _MSC_VER
