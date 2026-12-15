// Win32 entry points used by the later PopCap/SexyApp titles (Unicode builds,
// palette and GDI fallbacks, joystick probes, version resources). Most are
// thin: the renderer is DirectDraw/Direct3D over Vulkan, so GDI only ever
// sees fallback paths, and there is no joystick, MCI device or network.
#include "recomp_runtime.h"
#include "win32_abi.h"
#include "win32_sync.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RESULT(mod, fn, value, count) \
    WIN32_IMPORT(mod, fn) { return_stdcall(cpu, (uint32_t)(value), count); }

uint32_t win32_input_window(void);
bool win32_wait_for_input(Cpu *cpu, uint32_t ms);
uint32_t guest_block_size(uint32_t address);

// ANSI implementations the wide forms forward to. The MSG, window long and
// message arguments are identical in both character sets.
void imp_user32__PeekMessageA(Cpu *cpu);
void imp_user32__GetMessageA(Cpu *cpu);
void imp_user32__DispatchMessageA(Cpu *cpu);
void imp_user32__PostMessageA(Cpu *cpu);
void imp_user32__DefWindowProcA(Cpu *cpu);
void imp_user32__GetWindowLongA(Cpu *cpu);
void imp_user32__SetWindowLongA(Cpu *cpu);
void imp_advapi32__RegOpenKeyExA(Cpu *cpu);
void imp_shell32__SHGetFolderPathW(Cpu *cpu);
void imp_kernel32__GetDateFormatW(Cpu *cpu);
void imp_kernel32__GetTimeFormatW(Cpu *cpu);

WIN32_IMPORT(user32, PeekMessageW)     { imp_user32__PeekMessageA(cpu); }
WIN32_IMPORT(user32, GetMessageW)      { imp_user32__GetMessageA(cpu); }
WIN32_IMPORT(user32, DispatchMessageW) { imp_user32__DispatchMessageA(cpu); }
WIN32_IMPORT(user32, PostMessageW)     { imp_user32__PostMessageA(cpu); }
WIN32_IMPORT(user32, DefWindowProcW)   { imp_user32__DefWindowProcA(cpu); }
WIN32_IMPORT(user32, GetWindowLongW)   { imp_user32__GetWindowLongA(cpu); }
WIN32_IMPORT(user32, SetWindowLongW)   { imp_user32__SetWindowLongA(cpu); }
WIN32_IMPORT(shfolder, SHGetFolderPathW) { imp_shell32__SHGetFolderPathW(cpu); }

// ---------------------------------------------------------------------------
// String helpers
// ---------------------------------------------------------------------------
static uint32_t wide_len(uint32_t at) {
    uint32_t n = 0;
    while (at && recomp_read16(at + 2 * n)) ++n;
    return n;
}

// Guest-heap copies, freed by the caller with guest_free.
static uint32_t guest_narrow(uint32_t wide) {
    uint32_t n = wide_len(wide), out = guest_alloc(n + 1);
    for (uint32_t i = 0; out && i <= n; ++i)
        recomp_write8(out + i, (uint8_t)(i < n ? recomp_read16(wide + 2 * i) : 0));
    return out;
}

static uint32_t guest_widen(uint32_t narrow) {
    uint32_t n = narrow ? (uint32_t)strlen((const char *)guest_ptr(narrow)) : 0;
    uint32_t out = guest_alloc(2 * (n + 1));
    for (uint32_t i = 0; out && i <= n; ++i)
        recomp_write16(out + 2 * i, i < n ? recomp_read8(narrow + i) : 0);
    return out;
}

WIN32_IMPORT(advapi32, RegOpenKeyExW) {
    uint32_t wide = ARG32(1), narrow = wide ? guest_narrow(wide) : 0;
    recomp_write32(cpu->esp + 8, narrow);
    imp_advapi32__RegOpenKeyExA(cpu);
    if (narrow) guest_free(narrow);
}

// GetDateFormatA / GetTimeFormatA: widen the picture, format wide, narrow.
static void calendar_ansi(Cpu *cpu, bool date) {
    uint32_t format = ARG32(3), out = ARG32(4), capacity = ARG32(5);
    uint32_t wide_format = format ? guest_widen(format) : 0;
    uint32_t wide_out = capacity ? guest_alloc(2 * capacity) : 0;
    uint32_t esp = cpu->esp;
    recomp_write32(esp + 16, wide_format);
    recomp_write32(esp + 20, wide_out);
    if (date) imp_kernel32__GetDateFormatW(cpu); else imp_kernel32__GetTimeFormatW(cpu);
    uint32_t n = cpu->eax;
    if (n && out && wide_out)
        for (uint32_t i = 0; i < n && i < capacity; ++i)
            recomp_write8(out + i, (uint8_t)recomp_read16(wide_out + 2 * i));
    if (wide_format) guest_free(wide_format);
    if (wide_out) guest_free(wide_out);
}
WIN32_IMPORT(kernel32, GetDateFormatA) { calendar_ansi(cpu, true); }
WIN32_IMPORT(kernel32, GetTimeFormatA) { calendar_ansi(cpu, false); }

// GetNumberFormatA(locale, flags, value, format, out, capacity): US grouping.
WIN32_IMPORT(kernel32, GetNumberFormatA) {
    const char *value = guest_ptr(ARG32(2));
    uint32_t out = ARG32(4), capacity = ARG32(5);
    char text[96], result[128];
    snprintf(text, sizeof(text), "%s", value ? value : "0");
    const char *digits = text;
    bool negative = *digits == '-';
    if (negative) ++digits;
    const char *dot = strchr(digits, '.');
    size_t whole = dot ? (size_t)(dot - digits) : strlen(digits), r = 0;
    if (negative) result[r++] = '-';
    for (size_t i = 0; i < whole && r + 2 < sizeof(result); ++i) {
        if (i && (whole - i) % 3 == 0) result[r++] = ',';
        result[r++] = digits[i];
    }
    if (dot) for (const char *p = dot; *p && r + 1 < sizeof(result); ++p) result[r++] = *p;
    result[r] = 0;
    uint32_t needed = (uint32_t)r + 1;
    if (!capacity) { return_stdcall(cpu, needed, 6); return; }
    if (capacity < needed) { win32_set_last_error(ERROR_INSUFFICIENT_BUFFER); return_stdcall(cpu, 0, 6); return; }
    memcpy(guest_ptr(out), result, needed);
    return_stdcall(cpu, needed, 6);
}

// ---------------------------------------------------------------------------
// kernel32
// ---------------------------------------------------------------------------
WIN32_IMPORT(kernel32, GetVersionExW) {
    uint32_t info = ARG32(0), size = recomp_read32(info);
    if (size < 276 || size > 284) { return_stdcall(cpu, 0, 1); return; }
    memset(guest_ptr(info + 4), 0, size - 4);
    recomp_write32(info + 4, 5);       // Windows XP, as the ANSI form reports
    recomp_write32(info + 8, 1);
    recomp_write32(info + 12, 2600);
    recomp_write32(info + 16, 2);
    return_stdcall(cpu, 1, 1);
}

WIN32_IMPORT(kernel32, DebugBreak) { return_stdcall_void(cpu, 0); }
RESULT(kernel32, TerminateThread, 0, 2)
RESULT(kernel32, GetUserDefaultLangID, 0x0409, 0)
RESULT(kernel32, IsBadCodePtr, ARG32(0) == 0, 1)
RESULT(kernel32, IsBadReadPtr, ARG32(0) == 0 && ARG32(1) != 0, 2)

WIN32_IMPORT(kernel32, GlobalSize) {
    uint32_t size = ARG32(0) ? guest_block_size(ARG32(0)) : 0;
    return_stdcall(cpu, size, 1);
}

// FormatMessageA(flags, source, id, language, buffer, size, arguments).
// Games format their own UI text with it (FROM_STRING with %1!s! inserts),
// so the insert syntax is implemented in full.
#define FM_ALLOCATE_BUFFER  0x0100u
#define FM_IGNORE_INSERTS   0x0200u
#define FM_FROM_STRING      0x0400u
#define FM_FROM_HMODULE     0x0800u
#define FM_ARGUMENT_ARRAY   0x2000u
bool recomp_is_module_base(uint32_t base);
uint32_t recomp_message_table_entry(uint32_t module, uint32_t id, bool *wide);

static void fm_put(char *out, size_t *n, size_t cap, char c) { if (*n + 1 < cap) out[(*n)++] = c; }

WIN32_IMPORT(kernel32, FormatMessageA) {
    uint32_t flags = ARG32(0), source = ARG32(1), id = ARG32(2);
    uint32_t buffer = ARG32(4), size = ARG32(5), arguments = ARG32(6);
    char text[4096], pattern[2048];
    size_t n = 0;
    // The message text.
    if (flags & FM_FROM_STRING) {
        snprintf(pattern, sizeof(pattern), "%s", source ? (const char *)guest_ptr(source) : "");
    } else {
        bool wide = false;
        uint32_t entry = (flags & FM_FROM_HMODULE) ? recomp_message_table_entry(source, id, &wide) : 0;
        if (entry) {
            size_t k = 0;
            for (; k + 1 < sizeof(pattern); ++k) {
                uint16_t c = wide ? recomp_read16(entry + 2 * (uint32_t)k) : recomp_read8(entry + (uint32_t)k);
                if (!c) break;
                pattern[k] = c < 256 ? (char)c : '?';
            }
            pattern[k] = 0;
        } else {
            snprintf(pattern, sizeof(pattern), "Error %u%%n", id);
        }
    }
    // Inserts read 32-bit slots from an array, or from the va_list a
    // va_list* points at.
    uint32_t args = 0;
    if (arguments) args = (flags & FM_ARGUMENT_ARRAY) ? arguments : recomp_read32(arguments);
    for (const char *p = pattern; *p; ++p) {
        if (*p != '%') { fm_put(text, &n, sizeof(text), *p); continue; }
        char c = *++p;
        if (!c) break;
        if (c == '0') break;
        if (c == 'n') { fm_put(text, &n, sizeof(text), '\r'); fm_put(text, &n, sizeof(text), '\n'); continue; }
        if (c == 'r') { fm_put(text, &n, sizeof(text), '\r'); continue; }
        if (c == 't') { fm_put(text, &n, sizeof(text), '\t'); continue; }
        if (c < '1' || c > '9') { fm_put(text, &n, sizeof(text), c); continue; }
        unsigned index = (unsigned)(c - '0');
        if (p[1] >= '0' && p[1] <= '9') index = index * 10 + (unsigned)(*++p - '0');
        char spec[32] = "s";
        if (p[1] == '!') {
            const char *end = strchr(p + 2, '!');
            if (end && end - (p + 2) < (long)sizeof(spec)) {
                memcpy(spec, p + 2, (size_t)(end - (p + 2)));
                spec[end - (p + 2)] = 0;
                p = end;
            }
        }
        if (flags & FM_IGNORE_INSERTS || !args) {
            char raw[48];
            snprintf(raw, sizeof(raw), "%%%u", index);
            for (char *r = raw; *r; ++r) fm_put(text, &n, sizeof(text), *r);
            continue;
        }
        uint32_t value = recomp_read32(args + 4 * (index - 1));
        char piece[1024], fmt[40];
        char conv = spec[strlen(spec) - 1];
        if (conv == 's' || conv == 'S') {
            bool wide_arg = conv == 'S' || strstr(spec, "ls") || strstr(spec, "ws");
            char str[1000];
            size_t k = 0;
            for (; value && k + 1 < sizeof(str); ++k) {
                uint16_t ch = wide_arg ? recomp_read16(value + 2 * (uint32_t)k) : recomp_read8(value + (uint32_t)k);
                if (!ch) break;
                str[k] = ch < 256 ? (char)ch : '?';
            }
            str[k] = 0;
            // Keep width and precision; the length modifier is not C's.
            size_t m = 0;
            fmt[m++] = '%';
            for (const char *q = spec; *q && m + 2 < sizeof(fmt); ++q)
                if ((*q >= '0' && *q <= '9') || *q == '-' || *q == '.') fmt[m++] = *q;
            fmt[m++] = 's'; fmt[m] = 0;
            snprintf(piece, sizeof(piece), fmt, str);
        } else {
            size_t m = 0;
            fmt[m++] = '%';
            for (const char *q = spec; *q && m + 2 < sizeof(fmt); ++q)
                if (*q != 'l' && *q != 'h' && *q != 'I' && *q != 'w') fmt[m++] = *q;
            fmt[m] = 0;
            if (conv == 'c' || conv == 'C') snprintf(piece, sizeof(piece), "%c", (char)value);
            else snprintf(piece, sizeof(piece), fmt, value);
        }
        for (char *r = piece; *r; ++r) fm_put(text, &n, sizeof(text), *r);
    }
    text[n] = 0;
    if (flags & FM_ALLOCATE_BUFFER) {
        uint32_t block = guest_alloc((uint32_t)n + 1);
        if (!block || !buffer) { return_stdcall(cpu, 0, 7); return; }
        memcpy(guest_ptr(block), text, n + 1);
        recomp_write32(buffer, block);
    } else {
        if (!buffer || size <= n) {
            win32_set_last_error(ERROR_INSUFFICIENT_BUFFER);
            return_stdcall(cpu, 0, 7);
            return;
        }
        memcpy(guest_ptr(buffer), text, n + 1);
    }
    return_stdcall(cpu, (uint32_t)n, 7);
}

// ---------------------------------------------------------------------------
// advapi32: the registry is a flat file; enumeration reports no entries.
// ---------------------------------------------------------------------------
RESULT(advapi32, RegDeleteKeyA, ERROR_FILE_NOT_FOUND, 2)
RESULT(advapi32, RegEnumKeyExA, 259u, 8)     // ERROR_NO_MORE_ITEMS
RESULT(advapi32, RegEnumValueA, 259u, 8)

// ---------------------------------------------------------------------------
// shell32 / shlwapi / version / wininet
// ---------------------------------------------------------------------------
RESULT(shell32, ShellExecuteW, 2u, 6)        // SE_ERR_FILENOTFOUND: no browser hand-off

WIN32_IMPORT(shlwapi, PathIsRelativeA) {
    const char *path = guest_ptr(ARG32(0));
    bool relative = path && !(path[0] == '\\' || path[0] == '/' || (path[0] && path[1] == ':'));
    return_stdcall(cpu, relative, 1);
}

// No version resource is offered; callers fall back to their built-in strings.

// Offline: update checks and ad fetches fail the way a disconnected PC does.
RESULT(wininet, InternetOpenUrlA, 0, 6)
RESULT(wininet, InternetReadFile, 0, 4)

// ---------------------------------------------------------------------------
// winmm: no joystick and no MCI CD audio.
// ---------------------------------------------------------------------------
RESULT(winmm, joyGetNumDevs, 0, 0)
RESULT(winmm, joyGetDevCapsW, 167u, 3)       // JOYERR_UNPLUGGED
RESULT(winmm, joyGetPosEx, 167u, 2)
RESULT(winmm, mciSendCommandW, 263u, 4)      // MCIERR_INVALID_DEVICE_NAME
WIN32_IMPORT(winmm, mciGetErrorStringA) {
    if (ARG32(1) && ARG32(2)) recomp_write8(ARG32(1), 0);
    return_stdcall(cpu, 1, 3);
}

// ---------------------------------------------------------------------------
// gdi32: palettes and blits only matter to the 8-bit and windowed GDI paths.
// ---------------------------------------------------------------------------
#define GDI_OBJECT 0x00330001u
RESULT(gdi32, CreateCompatibleBitmap, GDI_OBJECT + 1, 3)
RESULT(gdi32, CreatePalette, GDI_OBJECT + 2, 1)
RESULT(gdi32, GetSystemPaletteUse, 1, 1)     // SYSPAL_STATIC
RESULT(gdi32, RealizePalette, 0, 1)
RESULT(gdi32, SelectPalette, GDI_OBJECT + 2, 3)
RESULT(gdi32, SetPaletteEntries, ARG32(2), 4)
RESULT(gdi32, SetSystemPaletteUse, 1, 2)
RESULT(gdi32, UnrealizeObject, 1, 1)

WIN32_IMPORT(gdi32, GetDeviceGammaRamp) {
    uint32_t ramp = ARG32(1);
    if (!ramp) { return_stdcall(cpu, 0, 2); return; }
    for (uint32_t c = 0; c < 3; ++c)
        for (uint32_t i = 0; i < 256; ++i)
            recomp_write16(ramp + (c * 256 + i) * 2, (uint16_t)(i * 257u));
    return_stdcall(cpu, 1, 2);
}

// ---------------------------------------------------------------------------
// user32
// ---------------------------------------------------------------------------
#define USER_OBJECT 0x00440001u
RESULT(user32, ChangeDisplaySettingsW, 0, 2)  // DISP_CHANGE_SUCCESSFUL
RESULT(user32, CreateIconFromResourceEx, USER_OBJECT + 1, 7)
RESULT(user32, DestroyIcon, 1, 1)
RESULT(user32, GetClassInfoW, 0, 3)
RESULT(user32, GetCursor, USER_OBJECT + 2, 0)
RESULT(user32, GetMenu, 0, 1)
RESULT(user32, SetMenu, 1, 2)
RESULT(user32, GetParent, 0, 1)
RESULT(user32, IsZoomed, 0, 1)
RESULT(user32, IsWindowEnabled, 1, 1)
RESULT(user32, CloseWindow, 1, 1)
RESULT(user32, OpenIcon, 1, 1)
RESULT(user32, LoadImageW, USER_OBJECT + 3, 6)
RESULT(user32, LoadKeyboardLayoutW, 0x04090409u, 2)
RESULT(user32, MapWindowPoints, 0, 4)
RESULT(user32, SetClassLongW, 0, 3)
RESULT(user32, SetWindowTextW, 1, 2)
RESULT(user32, UnregisterClassW, 1, 2)

WIN32_IMPORT(user32, CallWindowProcW) {
    uint32_t proc = ARG32(0);
    uint32_t args[] = { ARG32(1), ARG32(2), ARG32(3), ARG32(4) };
    uint32_t result = proc ? recomp_call_guest(cpu, proc, 4, args) : 0;
    return_stdcall(cpu, result, 5);
}

WIN32_IMPORT(user32, PtInRect) {
    uint32_t rect = ARG32(0);
    int32_t x = (int32_t)ARG32(1), y = (int32_t)ARG32(2);
    bool inside = rect &&
        x >= (int32_t)recomp_read32(rect) && x < (int32_t)recomp_read32(rect + 8) &&
        y >= (int32_t)recomp_read32(rect + 4) && y < (int32_t)recomp_read32(rect + 12);
    return_stdcall(cpu, inside, 3);
}

WIN32_IMPORT(user32, GetKeyboardLayoutNameW) {
    static const char name[] = "00000409";
    uint32_t out = ARG32(0);
    for (unsigned i = 0; out && i < sizeof(name); ++i) recomp_write16(out + 2 * i, (uint8_t)name[i]);
    return_stdcall(cpu, out != 0, 1);
}

WIN32_IMPORT(user32, GetKeyboardState) {
    if (ARG32(0)) memset(guest_ptr(ARG32(0)), 0, 256);
    return_stdcall(cpu, ARG32(0) != 0, 1);
}

// Virtual keys for letters, digits and space are their ASCII codes.
static uint32_t vk_char(uint32_t vk, bool shift) {
    if (vk >= 'A' && vk <= 'Z') return shift ? vk : vk + 32u;
    if ((vk >= '0' && vk <= '9') || vk == ' ') return vk;
    if (vk == 0x0d) return '\r';
    if (vk == 0x08) return '\b';
    return 0;
}

static void map_virtual_key(Cpu *cpu, unsigned argc) {
    uint32_t code = ARG32(0), type = ARG32(1);
    uint32_t value = type == 2 ? vk_char(code, true) : code;   // MAPVK_VK_TO_CHAR: uppercase
    return_stdcall(cpu, value, argc);
}
WIN32_IMPORT(user32, MapVirtualKeyW)   { map_virtual_key(cpu, 2); }
WIN32_IMPORT(user32, MapVirtualKeyExW) { map_virtual_key(cpu, 3); }

static bool shift_down(uint32_t state) {
    return state && (recomp_read8(state + 0x10) & 0x80u);
}
WIN32_IMPORT(user32, ToAsciiEx) {
    uint32_t c = vk_char(ARG32(0), shift_down(ARG32(2)));
    if (c && ARG32(3)) recomp_write16(ARG32(3), (uint16_t)c);
    return_stdcall(cpu, c ? 1u : 0u, 6);
}
WIN32_IMPORT(user32, ToUnicode) {
    uint32_t c = vk_char(ARG32(0), shift_down(ARG32(2)));
    if (c && ARG32(3) && ARG32(4)) recomp_write16(ARG32(3), (uint16_t)c);
    return_stdcall(cpu, c && ARG32(4) ? 1u : 0u, 6);
}

WIN32_IMPORT(user32, CharUpperA) {
    uint32_t arg = ARG32(0);
    if (arg < 0x10000u) { return_stdcall(cpu, (uint32_t)toupper((int)(arg & 0xff)), 1); return; }
    for (uint32_t p = arg; recomp_read8(p); ++p)
        recomp_write8(p, (uint8_t)toupper(recomp_read8(p)));
    return_stdcall(cpu, arg, 1);
}

// MsgWaitForMultipleObjects(count, handles, all, ms, mask). With handles the
// objects are polled in short slices so input still wakes the caller.
WIN32_IMPORT(user32, MsgWaitForMultipleObjects) {
    uint32_t count = ARG32(0), handles = ARG32(1), all = ARG32(2), ms = ARG32(3);
    if (count == 0 || !handles) {
        uint32_t result = win32_wait_for_input(cpu, ms) ? 0u : 0x102u;   // WAIT_TIMEOUT
        return_stdcall(cpu, result, 5);
        return;
    }
    uint32_t list[64];
    if (count > 64) count = 64;
    for (uint32_t i = 0; i < count; ++i) list[i] = recomp_read32(handles + 4 * i);
    uint64_t waited = 0;
    for (;;) {
        uint32_t slice = ms == UINT32_MAX ? 5u : (ms - waited < 5u ? (uint32_t)(ms - waited) : 5u);
        uint32_t r = win32_wait_handles(cpu, list, count, all != 0, slice, false);
        if (r != 0x102u) { return_stdcall(cpu, r, 5); return; }
        if (win32_wait_for_input(cpu, 0)) { return_stdcall(cpu, count, 5); return; }
        waited += slice;
        if (ms != UINT32_MAX && waited >= ms) { return_stdcall(cpu, 0x102u, 5); return; }
    }
}

// wsprintfW(buffer, format, ...): cdecl, at most 1024 characters.
WIN32_IMPORT(user32, wsprintfW) {
    uint32_t out = ARG32(0), format = ARG32(1);
    unsigned arg = 2;
    uint32_t n = 0;
    #define PUT(ch) do { if (n < 1023) recomp_write16(out + 2 * n++, (uint16_t)(ch)); } while (0)
    for (uint32_t i = 0;; ++i) {
        uint16_t c = recomp_read16(format + 2 * i);
        if (!c) break;
        if (c != '%') { PUT(c); continue; }
        c = recomp_read16(format + 2 * ++i);
        if (c == '%') { PUT('%'); continue; }
        bool left = false, zero = false;
        for (;; c = recomp_read16(format + 2 * ++i)) {
            if (c == '-') left = true; else if (c == '0') zero = true;
            else if (c != '#') break;
        }
        unsigned width = 0, precision = UINT32_MAX;
        while (c >= '0' && c <= '9') { width = width * 10 + (c - '0'); c = recomp_read16(format + 2 * ++i); }
        if (c == '.') {
            precision = 0;
            c = recomp_read16(format + 2 * ++i);
            while (c >= '0' && c <= '9') { precision = precision * 10 + (c - '0'); c = recomp_read16(format + 2 * ++i); }
        }
        bool narrow = false;
        while (c == 'l' || c == 'h' || c == 'I') {
            if (c == 'h') narrow = true;
            c = recomp_read16(format + 2 * ++i);
        }
        char text[40];
        int len = 0;
        uint32_t value = ARG32(arg++);
        switch (c) {
        case 'd': case 'i': len = snprintf(text, sizeof(text), "%d", (int32_t)value); break;
        case 'u': len = snprintf(text, sizeof(text), "%u", value); break;
        case 'x': len = snprintf(text, sizeof(text), "%x", value); break;
        case 'X': len = snprintf(text, sizeof(text), "%X", value); break;
        case 'c': case 'C': text[0] = 0; len = -1; break;
        case 's': case 'S': len = -2; break;
        default: len = 0; break;
        }
        if (len == -1) {
            unsigned pad = width > 1 ? width - 1 : 0;
            if (!left) while (pad--) PUT(' ');
            PUT(value & 0xffffu);
            if (left) while (pad--) PUT(' ');
            continue;
        }
        if (len == -2) {
            // %s is wide in wsprintfW; %S and %hs are narrow.
            bool ansi = c == 'S' || narrow;
            uint32_t length = 0;
            if (value) while (length < precision && (ansi ? recomp_read8(value + length) : recomp_read16(value + 2 * length))) ++length;
            unsigned pad = width > length ? width - length : 0;
            if (!left) while (pad--) PUT(' ');
            for (uint32_t k = 0; k < length; ++k) PUT(ansi ? recomp_read8(value + k) : recomp_read16(value + 2 * k));
            if (left) while (pad--) PUT(' ');
            continue;
        }
        unsigned pad = width > (unsigned)len ? width - (unsigned)len : 0;
        int start = 0;
        if (!left && zero && text[0] == '-') { PUT('-'); start = 1; }
        if (!left) while (pad--) PUT(zero ? '0' : ' ');
        for (int k = start; k < len; ++k) PUT(text[k]);
        if (left) while (pad--) PUT(' ');
    }
    #undef PUT
    recomp_write16(out + 2 * n, 0);
    return_cdecl(cpu, n);
}

// Talismania extras.
RESULT(gdi32, GetPixel, 0, 3)
RESULT(gdi32, SetPixel, 0, 4)
RESULT(user32, CreateIconIndirect, USER_OBJECT + 4, 1)
RESULT(user32, TrackMouseEvent, 1, 1)
WIN32_IMPORT(user32, CharLowerA) {
    uint32_t arg = ARG32(0);
    if (arg < 0x10000u) { return_stdcall(cpu, (uint32_t)tolower((int)(arg & 0xff)), 1); return; }
    for (uint32_t p = arg; recomp_read8(p); ++p)
        recomp_write8(p, (uint8_t)tolower(recomp_read8(p)));
    return_stdcall(cpu, arg, 1);
}

// GetDIBits(hdc, hbm, start, lines, bits, info, usage): with no bits it fills
// in the bitmap format. The screen is 32-bit BGRA, reported as BI_BITFIELDS.
WIN32_IMPORT(gdi32, GetDIBits) {
    uint32_t lines = ARG32(3), bits = ARG32(4), info = ARG32(5);
    if (!info || recomp_read32(info) < 40) { return_stdcall(cpu, 0, 7); return; }
    recomp_write32(info + 4, 1);          // biWidth
    recomp_write32(info + 8, 1);          // biHeight
    recomp_write16(info + 12, 1);         // biPlanes
    recomp_write16(info + 14, 32);        // biBitCount
    recomp_write32(info + 16, 3);         // BI_BITFIELDS
    recomp_write32(info + 20, 4);         // biSizeImage
    recomp_write32(info + 40, 0x00FF0000u);
    recomp_write32(info + 44, 0x0000FF00u);
    recomp_write32(info + 48, 0x000000FFu);
    if (bits && lines) memset(guest_ptr(bits), 0, 4u * lines);
    return_stdcall(cpu, bits ? lines : 1u, 7);
}

// A standard 256-colour system palette: 6x6x6 cube, then a grey ramp.
WIN32_IMPORT(gdi32, GetSystemPaletteEntries) {
    uint32_t start = ARG32(1), count = ARG32(2), out = ARG32(3);
    if (!out) { return_stdcall(cpu, 256, 4); return; }
    uint32_t n = 0;
    for (uint32_t i = start; i < 256 && n < count; ++i, ++n) {
        uint8_t r, g, b;
        if (i < 216) { r = (uint8_t)((i / 36) * 51); g = (uint8_t)(((i / 6) % 6) * 51); b = (uint8_t)((i % 6) * 51); }
        else { r = g = b = (uint8_t)((i - 216) * 255 / 39); }
        recomp_write32(out + 4 * n, (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16);
    }
    return_stdcall(cpu, n, 4);
}

bool guest_widget_visible(uint32_t widget, uint32_t root_ptr, uint32_t parent_off,
                          uint32_t flags_off, uint32_t mask_off, uint32_t opacity_off) {
    uint32_t root = recomp_read32(root_ptr);
    for (int depth = 0; widget && depth < 64; ++depth) {
        if (widget == root) return true;
        uint32_t opacity = recomp_read32(widget + opacity_off);
        if (!(recomp_read8(widget + flags_off) & ~recomp_read8(widget + mask_off) & 1) ||
            !(opacity & 0x7FFFFFFFu))
            return false;
        widget = recomp_read32(widget + parent_off);
    }
    return false;
}
