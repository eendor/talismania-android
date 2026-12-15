// Generic Win32 pieces first; Steam and the codec CRT stay Revenge-only.
#include "recomp_runtime.h"
#include "win32_abi.h"
#include <string.h>
#include <strings.h>
#include <ctype.h>

// PE resources are indexed by type, name, then language. Directory offsets
// are relative to the resource root, while data RVAs use the module base.
bool recomp_is_module_base(uint32_t base);
static uint32_t resource_entry(uint32_t root, uint32_t dir, uint32_t id, bool first) {
    uint32_t count = recomp_read16(dir + 12) + recomp_read16(dir + 14);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t entry = dir + 16 + i * 8, key = recomp_read32(entry);
        if (!first && (key & 0x80000000u)) {
            if (id <= 65535) continue;
            uint32_t str = root + (key & 0x7fffffffu), n = recomp_read16(str);
            const unsigned char *text = guest_ptr(id);
            if (strlen((const char *)text) != n) continue;
            uint32_t j = 0;
            while (j < n && toupper(text[j]) == recomp_read16(str + 2 + j*2)) ++j;
            if (j != n) continue;
        } else if (!first && key != id) continue;
        return root + (recomp_read32(entry + 4) & 0x7fffffffu);
    }
    return 0;
}
WIN32_IMPORT(kernel32, FindResourceA) {
    uint32_t base = ARG32(0) ? ARG32(0) : 0x400000u, item = 0;
    if (recomp_is_module_base(base)) {
        uint32_t pe = base + recomp_read32(base + 0x3c);
        uint32_t rva = recomp_read32(pe + 0x88), root = base + rva;
        if (rva) item = resource_entry(root, root, ARG32(2), false);
        if (item) item = resource_entry(root, item, ARG32(1), false);
        if (item) item = resource_entry(root, item, 0, true);
    }
    return_stdcall(cpu, item, 3);
}
// Wide names: narrow copies in guest memory, then the ANSI lookup.
static uint32_t narrow_name(uint32_t wide) {
    if (wide < 0x10000u) return wide;              // MAKEINTRESOURCE
    uint32_t n = 0;
    while (recomp_read16(wide + 2 * n)) ++n;
    uint32_t out = guest_alloc(n + 1);
    for (uint32_t i = 0; out && i <= n; ++i) recomp_write8(out + i, (uint8_t)recomp_read16(wide + 2 * i));
    return out;
}
WIN32_IMPORT(kernel32, FindResourceW) {
    uint32_t name = narrow_name(ARG32(1)), type = narrow_name(ARG32(2));
    uint32_t wide_name = ARG32(1), wide_type = ARG32(2);
    recomp_write32(cpu->esp + 8, name);
    recomp_write32(cpu->esp + 12, type);
    impl_kernel32__FindResourceA(cpu);
    if (wide_name >= 0x10000u && name) guest_free(name);
    if (wide_type >= 0x10000u && type) guest_free(type);
}
// LoadString: RT_STRING blocks hold 16 counted UTF-16 strings each; string
// id lives in block (id >> 4) + 1 at index id & 15.
static uint32_t string_resource(uint32_t module, uint32_t id, uint32_t *length) {
    uint32_t base = module ? module : 0x400000u, item = 0;
    if (!recomp_is_module_base(base)) return 0;
    uint32_t pe = base + recomp_read32(base + 0x3c);
    uint32_t rva = recomp_read32(pe + 0x88), root = base + rva;
    if (!rva) return 0;
    item = resource_entry(root, root, 6, false);
    if (item) item = resource_entry(root, item, (id >> 4) + 1, false);
    if (item) item = resource_entry(root, item, 0, true);
    if (!item) return 0;
    uint32_t at = base + recomp_read32(item);
    for (uint32_t i = 0; i < (id & 15u); ++i) at += 2u + 2u * recomp_read16(at);
    *length = recomp_read16(at);
    return *length ? at + 2 : 0;
}
static void load_string(Cpu *cpu, bool wide) {
    uint32_t out = ARG32(2), capacity = ARG32(3), length = 0;
    uint32_t text = string_resource(ARG32(0), ARG32(1) & 0xffffu, &length);
    if (!out) { return_stdcall(cpu, 0, 4); return; }
    if (wide && capacity == 0) {           // read-only pointer to the resource
        recomp_write32(out, text);
        return_stdcall(cpu, text ? length : 0, 4);
        return;
    }
    if (!capacity) { return_stdcall(cpu, 0, 4); return; }
    uint32_t n = text ? (length < capacity - 1 ? length : capacity - 1) : 0;
    for (uint32_t i = 0; i < n; ++i) {
        uint16_t c = recomp_read16(text + 2 * i);
        if (wide) recomp_write16(out + 2 * i, c);
        else recomp_write8(out + i, c < 256 ? (uint8_t)c : '?');
    }
    if (wide) recomp_write16(out + 2 * n, 0); else recomp_write8(out + n, 0);
    return_stdcall(cpu, n, 4);
}
WIN32_IMPORT(user32, LoadStringA) { load_string(cpu, false); }
WIN32_IMPORT(user32, LoadStringW) { load_string(cpu, true); }

WIN32_IMPORT(kernel32, LoadResource) {
    uint32_t base = ARG32(0) ? ARG32(0) : 0x400000u;
    return_stdcall(cpu, ARG32(1) ? base + recomp_read32(ARG32(1)) : 0, 2);
}
WIN32_IMPORT(kernel32, SizeofResource) {
    return_stdcall(cpu, ARG32(1) ? recomp_read32(ARG32(1)+4) : 0, 2);
}
WIN32_IMPORT(kernel32, LockResource) { return_stdcall(cpu, ARG32(0), 1); }

#ifdef ZUMA_REVENGE
// No Steam client on Android. Report the unavailable service to the guest.
#define NO_CLIENT(name) WIN32_IMPORT(steam_api, name) { return_cdecl(cpu, 0); }
NO_CLIENT(SteamAPI_Init)
NO_CLIENT(SteamAPI_RegisterCallback)
NO_CLIENT(SteamAPI_UnregisterCallback)
NO_CLIENT(SteamAPI_RunCallbacks)
NO_CLIENT(SteamUser)
NO_CLIENT(SteamUtils)

// The level-complete path invokes SetStat and StoreStats even when Steam
// initialization failed. Return an offline interface. Thiscall passes this
// in ECX and pops only the explicit arguments. No remote stats are submitted.
static void offline0(Cpu *cpu) { return_stdcall(cpu,0,0); }
static void offline1(Cpu *cpu) { return_stdcall(cpu,0,1); }
static void offline2(Cpu *cpu) { return_stdcall(cpu,0,2); }
static void offline4(Cpu *cpu) { return_stdcall(cpu,0,4); }
static void offline_get(Cpu *cpu) {
    if (ARG32(1)) recomp_write32(ARG32(1),0);
    return_stdcall(cpu,0,2);
}
WIN32_IMPORT(steam_api, SteamUserStats) {
    static uint32_t object;
    if (!object) {
        static const RecompFn methods[] = {
            offline0, offline_get, offline_get, offline2, offline2, offline4,
            offline_get, offline1, offline1, offline0, offline1, offline2,
            offline2, offline1, offline2, offline2, offline2, offline1
        };
        object = guest_alloc_zeroed(4 + sizeof(methods)/sizeof(methods[0])*4);
        if (object) {
            recomp_write32(object,object+4);
            for (unsigned i=0; i<sizeof(methods)/sizeof(methods[0]); ++i)
                recomp_write32(object+4+i*4,recomp_host_thunk(methods[i]));
        }
    }
    return_cdecl(cpu,object);
}

#endif

WIN32_IMPORT(kernel32, lstrlenW) {
    uint32_t p = ARG32(0), n = 0;
    while (p && recomp_read16(p + 2*n)) ++n;
    return_stdcall(cpu, n, 1);
}
WIN32_IMPORT(kernel32, InterlockedCompareExchange) {
    uint32_t expected = ARG32(2);
    __atomic_compare_exchange_n((uint32_t *)guest_ptr(ARG32(0)), &expected,
                                ARG32(1), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return_stdcall(cpu, expected, 3);
}
WIN32_IMPORT(oleaut32, VariantInit) {
    recomp_write16(ARG32(0), 0);
    return_stdcall_void(cpu, 1);
}
WIN32_IMPORT(oleaut32, SysStringLen) {
    uint32_t p = ARG32(0);
    return_stdcall(cpu, p ? recomp_read32(p - 4) / 2 : 0, 1);
}
WIN32_IMPORT(kernel32, GlobalMemoryStatus) {
    const uint32_t mb = 1u << 20;
    uint32_t status[] = {32, 50, 1024*mb, 512*mb, 1024*mb, 512*mb, 2048*mb, 1024*mb};
    memcpy(guest_ptr(ARG32(0)), status, sizeof(status));
    return_stdcall_void(cpu, 1);
}
static void get_name(Cpu *cpu, const char *name, int include_null) {
    uint32_t buf = ARG32(0), size = ARG32(1), n = strlen(name);
    int ok = buf && recomp_read32(size) > n;
    if (ok) memcpy(guest_ptr(buf), name, n+1);
    recomp_write32(size, n + (!ok || include_null));
    return_stdcall(cpu, ok, 2);
}
WIN32_IMPORT(kernel32, GetComputerNameA) { get_name(cpu, "Android", 0); }
WIN32_IMPORT(advapi32, GetUserNameA) { get_name(cpu, "Player", 1); }
#define RESULT(mod, fn, value, count) WIN32_IMPORT(mod, fn) { return_stdcall(cpu, value, count); }
RESULT(kernel32, OpenFileMappingA, 0, 3)
RESULT(kernel32, SetConsoleCtrlHandler, 1, 2)
RESULT(kernel32, Beep, 0, 2)
RESULT(user32, UnregisterClassA, 1, 2)
RESULT(user32, EnumDisplayDevicesA, 0, 4)
RESULT(user32, InvalidateRect, 1, 3)
RESULT(user32, EnumChildWindows, 1, 3)
RESULT(advapi32, RegEnumKeyA, 259, 4)
RESULT(shell32, ShellExecuteExA, 0, 1)
RESULT(ole32, CoUninitialize, 0, 0)
RESULT(wininet, InternetOpenA, 0, 5)
RESULT(wininet, InternetCloseHandle, 0, 1)
RESULT(gdi32, GdiFlush, 1, 0)

#ifdef ZUMA_REVENGE
// JPEG2000 DLL uses the 32-bit Microsoft C runtime.
static _Thread_local uint32_t crt_seed = 1;
WIN32_IMPORT(msvcrt, srand) {
    crt_seed = ARG32(0);
    return_cdecl(cpu, 0);
}
WIN32_IMPORT(msvcrt, rand) {
    crt_seed = crt_seed * 214013u + 2531011u;
    return_cdecl(cpu, (crt_seed >> 16) & 0x7fffu);
}
uint32_t guest_block_size(uint32_t addr);
uint32_t guest_realloc(uint32_t addr, uint32_t size);
WIN32_IMPORT(msvcrt, __dllonexit) {
    uint32_t fn = ARG32(0), first = ARG32(1), last = ARG32(2);
    uint32_t table = recomp_read32(first), used = recomp_read32(last) - table;
    uint32_t capacity = guest_block_size(table);
    if (used > capacity || used > UINT32_MAX - 128) { return_cdecl(cpu, 0); return; }
    if (capacity - used < 4) {
        table = guest_realloc(table, used + 128);
        if (!table) { return_cdecl(cpu, 0); return; }
        recomp_write32(first, table);
    }
    recomp_write32(table + used, fn);
    recomp_write32(last, table + used + 4);
    return_cdecl(cpu, fn);
}
WIN32_IMPORT(msvcrt, malloc) { return_cdecl(cpu, guest_alloc(ARG32(0))); }
WIN32_IMPORT(msvcrt, free) { guest_free(ARG32(0)); return_cdecl(cpu, 0); }
WIN32_IMPORT(msvcrt, __2_YAPAXI_Z) { imp_msvcrt__malloc(cpu); }
WIN32_IMPORT(msvcrt, __3_YAXPAX_Z) { imp_msvcrt__free(cpu); }
WIN32_IMPORT(msvcrt, _initterm) {
    uint32_t start = ARG32(0), end = ARG32(1);
    for (uint32_t p = start; p < end; p += 4) {
        uint32_t fn = recomp_read32(p);
        if (fn) recomp_call_guest(cpu, fn, 0, NULL);
    }
    return_cdecl(cpu, 0);
}
WIN32_IMPORT(msvcrt, _strnicmp) {
    return_cdecl(cpu, strncasecmp(guest_ptr(ARG32(0)), guest_ptr(ARG32(1)), ARG32(2)));
}
WIN32_IMPORT(msvcrt, _ftol) {
    int64_t value = (int64_t)cpu->st[cpu->st_top];
    cpu->st_top = (cpu->st_top + 1) & 7;
    cpu->edx = (uint64_t)value >> 32;
    return_cdecl(cpu, (uint32_t)value);
}
#endif

// ---------------------------------------------------------------------------
// version.dll over the image's own RT_VERSION resource. Any file name is
// answered with the game's version block: games query only themselves.
// ---------------------------------------------------------------------------
static uint32_t version_resource(uint32_t *size) {
    uint32_t base = 0x400000u, pe = base + recomp_read32(base + 0x3c);
    uint32_t rva = recomp_read32(pe + 0x88), root = base + rva, item = 0;
    if (!rva) return 0;
    item = resource_entry(root, root, 16, false);              // RT_VERSION
    if (item) item = resource_entry(root, item, 0, true);      // first name
    if (item) item = resource_entry(root, item, 0, true);      // first language
    if (!item) return 0;
    *size = recomp_read32(item + 4);
    return base + recomp_read32(item);
}
static void version_size(Cpu *cpu) {
    uint32_t size = 0;
    if (ARG32(1)) recomp_write32(ARG32(1), 0);
    if (!version_resource(&size)) win32_set_last_error(1813u);   // ERROR_RESOURCE_TYPE_NOT_FOUND
    // Windows reports room for an ANSI copy after the block as well.
    return_stdcall(cpu, size ? size * 2 : 0, 2);
}
static void version_info(Cpu *cpu) {
    uint32_t size = 0, data = version_resource(&size), length = ARG32(2), out = ARG32(3);
    if (!data || !out) { return_stdcall(cpu, 0, 4); return; }
    memset(guest_ptr(out), 0, length);
    memcpy(guest_ptr(out), guest_ptr(data), size < length ? size : length);
    return_stdcall(cpu, 1, 4);
}
WIN32_IMPORT(version, GetFileVersionInfoSizeA) { version_size(cpu); }
WIN32_IMPORT(version, GetFileVersionInfoSizeW) { version_size(cpu); }
WIN32_IMPORT(version, GetFileVersionInfoA) { version_info(cpu); }
WIN32_IMPORT(version, GetFileVersionInfoW) { version_info(cpu); }

// Walks the VS_VERSIONINFO tree: each node is wLength, wValueLength, wType,
// a UTF-16 key, padding to 4, the value, padding, then child nodes.
static uint32_t align4(uint32_t a) { return (a + 3u) & ~3u; }
static bool key_matches(uint32_t key, const char *name, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        uint16_t c = recomp_read16(key + 2 * (uint32_t)i);
        if (!c || tolower(c < 128 ? c : '?') != tolower((unsigned char)name[i])) return false;
    }
    return recomp_read16(key + 2 * (uint32_t)n) == 0;
}
static uint32_t node_value(uint32_t node, uint32_t *value_length, uint16_t *type) {
    uint32_t key = node + 6, k = 0;
    while (recomp_read16(key + 2 * k)) ++k;
    *value_length = recomp_read16(node + 2);
    *type = recomp_read16(node + 4);
    return align4(key + 2 * (k + 1));
}
static void query_value(Cpu *cpu, bool wide) {
    uint32_t block = ARG32(0), sub = ARG32(1), out_ptr = ARG32(2), out_len = ARG32(3);
    char path[256] = "";
    for (unsigned i = 0; sub && i + 1 < sizeof(path); ++i) {
        uint16_t c = wide ? recomp_read16(sub + 2 * i) : recomp_read8(sub + i);
        path[i] = c < 128 ? (char)c : '?';
        if (!c) break;
    }
    uint32_t node = block, value_length = 0;
    uint16_t type = 0;
    uint32_t value = node_value(node, &value_length, &type);
    const char *p = path;
    while (*p) {
        while (*p == '\\') ++p;
        if (!*p) break;
        const char *end = strchr(p, '\\');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        uint32_t limit = node + recomp_read16(node);
        uint32_t child = align4(value + value_length * (type == 1 ? 2u : 1u));
        uint32_t found = 0;
        while (child + 6 < limit && recomp_read16(child)) {
            if (key_matches(child + 6, p, n)) { found = child; break; }
            child = align4(child + recomp_read16(child));
        }
        if (!found) { return_stdcall(cpu, 0, 4); return; }
        node = found;
        value = node_value(node, &value_length, &type);
        p += n;
    }
    if (!value_length) { return_stdcall(cpu, 0, 4); return; }
    uint32_t result = value, units = value_length;
    if (type == 1 && !wide) {              // text value requested as ANSI
        result = guest_alloc(units + 1);
        for (uint32_t i = 0; result && i < units; ++i) {
            uint16_t c = recomp_read16(value + 2 * i);
            recomp_write8(result + i, c < 256 ? (uint8_t)c : '?');
        }
        if (result) recomp_write8(result + units, 0);
    }
    if (out_ptr) recomp_write32(out_ptr, result);
    if (out_len) recomp_write32(out_len, units);
    return_stdcall(cpu, result != 0, 4);
}
WIN32_IMPORT(version, VerQueryValueA) { query_value(cpu, false); }
WIN32_IMPORT(version, VerQueryValueW) { query_value(cpu, true); }

// RT_MESSAGETABLE (11): blocks of (low id, high id, offset); each entry is
// length, flags (1 = Unicode), text.
uint32_t recomp_message_table_entry(uint32_t module, uint32_t id, bool *wide) {
    uint32_t base = module ? module : 0x400000u, item = 0;
    if (!recomp_is_module_base(base)) return 0;
    uint32_t pe = base + recomp_read32(base + 0x3c);
    uint32_t rva = recomp_read32(pe + 0x88), root = base + rva;
    if (!rva) return 0;
    item = resource_entry(root, root, 11, false);
    if (item) item = resource_entry(root, item, 0, true);
    if (item) item = resource_entry(root, item, 0, true);
    if (!item) return 0;
    uint32_t table = base + recomp_read32(item), blocks = recomp_read32(table);
    for (uint32_t b = 0; b < blocks && b < 4096; ++b) {
        uint32_t low = recomp_read32(table + 4 + 12 * b), high = recomp_read32(table + 8 + 12 * b);
        if (id < low || id > high) continue;
        uint32_t entry = table + recomp_read32(table + 12 + 12 * b);
        for (uint32_t i = low; i < id; ++i) entry += recomp_read16(entry);
        *wide = recomp_read16(entry + 2) & 1u;
        return entry + 4;
    }
    return 0;
}
