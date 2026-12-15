// GDI presentation: memory DCs, DIB sections and blits to the window.
// SDL 1.2's windib driver (Amazing Adventures) keeps its screen in a DIB
// section and BitBlts dirty rectangles to the window DC. Those blits are
// gathered into a frame that the GPU scales onto the display.
#include "recomp_runtime.h"
#include "win32_abi.h"
#include "zvk.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define DIB_BASE 0x00080000u
#define DC_BASE  0x00050100u
#define MAX_DIBS 64
#define MAX_DCS  64

typedef struct {
    bool used;
    uint32_t bits;
    int32_t width, height;
    uint32_t bpp, stride;
    bool bottom_up;
    uint32_t mask[3];
    uint32_t palette[256];
} Dib;

typedef struct {
    bool used;
    uint32_t selected;
} MemDc;

static Dib g_dibs[MAX_DIBS];
static MemDc g_dcs[MAX_DCS];
static pthread_mutex_t g_gdi_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t *g_frame;
static bool g_dirty;
static ZvkTexture *g_texture;

static Dib *dib_of(uint32_t handle) {
    uint32_t i = handle - DIB_BASE - 1;
    return handle > DIB_BASE && i < MAX_DIBS && g_dibs[i].used ? &g_dibs[i] : NULL;
}

static MemDc *dc_of(uint32_t handle) {
    uint32_t i = handle - DC_BASE - 1;
    return handle > DC_BASE && i < MAX_DCS && g_dcs[i].used ? &g_dcs[i] : NULL;
}

static uint32_t channel(uint32_t pixel, uint32_t mask) {
    if (!mask) return 0;
    int shift = __builtin_ctz(mask);
    uint32_t v = (pixel & mask) >> shift, max = mask >> shift;
    return max == 255 ? v : (v * 255 + max / 2) / max;
}

static uint32_t dib_pixel(const Dib *d, const uint8_t *row, int32_t x) {
    switch (d->bpp) {
        case 32: {
            uint32_t p;
            memcpy(&p, row + 4 * x, 4);
            return channel(p, d->mask[0]) << 16 | channel(p, d->mask[1]) << 8 | channel(p, d->mask[2]);
        }
        case 24: return (uint32_t)row[3 * x + 2] << 16 | (uint32_t)row[3 * x + 1] << 8 | row[3 * x];
        case 16: {
            uint32_t p = (uint32_t)row[2 * x] | (uint32_t)row[2 * x + 1] << 8;
            return channel(p, d->mask[0]) << 16 | channel(p, d->mask[1]) << 8 | channel(p, d->mask[2]);
        }
        case 8: return d->palette[row[x]];
        default: return 0;
    }
}

static void read_masks(Dib *d, uint32_t info) {
    uint32_t compression = recomp_read32(info + 16);
    if (compression == 3 /* BI_BITFIELDS */) {
        for (int i = 0; i < 3; ++i) d->mask[i] = recomp_read32(info + 40 + 4 * i);
    } else if (d->bpp == 16) {
        d->mask[0] = 0x7C00; d->mask[1] = 0x03E0; d->mask[2] = 0x001F;
    } else {
        d->mask[0] = 0xFF0000; d->mask[1] = 0xFF00; d->mask[2] = 0xFF;
    }
    if (d->bpp <= 8) {
        uint32_t used = recomp_read32(info + 32);
        uint32_t count = used && used <= 256 ? used : 1u << d->bpp;
        for (uint32_t i = 0; i < count; ++i)
            d->palette[i] = recomp_read32(info + 40 + 4 * i) & 0xFFFFFFu;
    }
}

static void present_locked(void) {
    if (!g_dirty || !g_frame) return;
    g_dirty = false;
    if (!g_texture) {
        zvk_set_logical_size(DESKTOP_WIDTH, DESKTOP_HEIGHT);
        g_texture = zvk_texture_create(DESKTOP_WIDTH, DESKTOP_HEIGHT);
    }
    zvk_texture_upload(g_texture, g_frame);
    float w = (float)DESKTOP_WIDTH, h = (float)DESKTOP_HEIGHT;
    ZvkVertex v[4] = {
        { -0.5f, -0.5f, 0, 0, 0xFFFFFFFFu }, { w - 0.5f, -0.5f, 1, 0, 0xFFFFFFFFu },
        { -0.5f, h - 0.5f, 0, 1, 0xFFFFFFFFu }, { w - 0.5f, h - 0.5f, 1, 1, 0xFFFFFFFFu },
    };
    ZvkState state = { .texture = g_texture, .topology = ZVK_STRIP };
    zvk_draw(&state, v, 4);
    zvk_present();
}

void gdi_present_pending(void) {
    pthread_mutex_lock(&g_gdi_lock);
    present_locked();
    pthread_mutex_unlock(&g_gdi_lock);
}

// Copies part of a DIB onto the window frame.
static void blit_to_frame(const Dib *d, int32_t dx, int32_t dy, int32_t w, int32_t h,
                          int32_t sx, int32_t sy) {
    if (!g_frame) {
        g_frame = calloc((size_t)DESKTOP_WIDTH * DESKTOP_HEIGHT, 4);
        if (!g_frame) return;
    }
    for (int32_t y = 0; y < h; ++y) {
        int32_t fy = dy + y, by = sy + y;
        if (fy < 0 || fy >= DESKTOP_HEIGHT || by < 0 || by >= d->height) continue;
        int32_t row_index = d->bottom_up ? d->height - 1 - by : by;
        const uint8_t *row = recomp_ptr(d->bits + (uint32_t)row_index * d->stride);
        uint32_t *out = g_frame + (size_t)fy * DESKTOP_WIDTH;
        for (int32_t x = 0; x < w; ++x) {
            int32_t fx = dx + x, bx = sx + x;
            if (fx < 0 || fx >= DESKTOP_WIDTH || bx < 0 || bx >= d->width) continue;
            out[fx] = 0xFF000000u | dib_pixel(d, row, bx);
        }
    }
    g_dirty = true;
}

WIN32_IMPORT(gdi32, CreateCompatibleDC) {
    uint32_t handle = 0;
    pthread_mutex_lock(&g_gdi_lock);
    for (uint32_t i = 0; i < MAX_DCS; ++i)
        if (!g_dcs[i].used) { g_dcs[i] = (MemDc){ .used = true }; handle = DC_BASE + 1 + i; break; }
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, handle ? handle : 0x00050003u, 1);
}

WIN32_IMPORT(gdi32, DeleteDC) {
    pthread_mutex_lock(&g_gdi_lock);
    MemDc *dc = dc_of(ARG32(0));
    if (dc) dc->used = false;
    present_locked();
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, 1, 1);
}

WIN32_IMPORT(gdi32, SelectObject) {
    uint32_t object = ARG32(1), previous = 0x00070001u;
    pthread_mutex_lock(&g_gdi_lock);
    MemDc *dc = dc_of(ARG32(0));
    if (dc && (dib_of(object) || (object & 0xFFFF0000u) == 0x00330000u)) {
        if (dc->selected) previous = dc->selected;
        dc->selected = object;
    }
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, previous, 2);
}

WIN32_IMPORT(gdi32, CreateDIBSection) {
    uint32_t info = ARG32(1), bits_out = ARG32(3);
    int32_t width = (int32_t)recomp_read32(info + 4), height = (int32_t)recomp_read32(info + 8);
    uint32_t bpp = recomp_read16(info + 14);
    bool bottom_up = height > 0;
    if (height < 0) height = -height;
    uint32_t stride = (((uint32_t)width * bpp + 31) / 32) * 4;
    uint32_t bits = width > 0 && width <= 4096 && height <= 4096
        ? guest_alloc_zeroed(stride * (uint32_t)height) : 0;
    if (bits_out) recomp_write32(bits_out, bits);
    uint32_t handle = 0;
    if (bits) {
        pthread_mutex_lock(&g_gdi_lock);
        for (uint32_t i = 0; i < MAX_DIBS; ++i) {
            if (g_dibs[i].used) continue;
            Dib *d = &g_dibs[i];
            *d = (Dib){ .used = true, .bits = bits, .width = width, .height = height,
                        .bpp = bpp, .stride = stride, .bottom_up = bottom_up };
            read_masks(d, info);
            handle = DIB_BASE + 1 + i;
            break;
        }
        pthread_mutex_unlock(&g_gdi_lock);
        if (!handle) handle = 0x00080FFFu;
    }
    return_stdcall(cpu, handle, 6);
}

WIN32_IMPORT(gdi32, DeleteObject) {
    pthread_mutex_lock(&g_gdi_lock);
    Dib *d = dib_of(ARG32(0));
    if (d) d->used = false;
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, 1, 1);
}

WIN32_IMPORT(gdi32, SetDIBColorTable) {
    uint32_t start = ARG32(1), count = ARG32(2), colors = ARG32(3);
    pthread_mutex_lock(&g_gdi_lock);
    MemDc *dc = dc_of(ARG32(0));
    Dib *d = dc ? dib_of(dc->selected) : NULL;
    if (d)
        for (uint32_t i = 0; i < count && start + i < 256; ++i)
            d->palette[start + i] = recomp_read32(colors + 4 * i) & 0xFFFFFFu;
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, count, 4);
}

WIN32_IMPORT(gdi32, BitBlt) {
    uint32_t dest = ARG32(0), src = ARG32(5);
    int32_t x = (int32_t)ARG32(1), y = (int32_t)ARG32(2), w = (int32_t)ARG32(3), h = (int32_t)ARG32(4);
    int32_t sx = (int32_t)ARG32(6), sy = (int32_t)ARG32(7);
    pthread_mutex_lock(&g_gdi_lock);
    MemDc *from = dc_of(src);
    Dib *d = from ? dib_of(from->selected) : NULL;
    if (d && !dc_of(dest)) {
        blit_to_frame(d, x, y, w, h, sx, sy);
        if (w >= DESKTOP_WIDTH && h >= DESKTOP_HEIGHT) present_locked();
    }
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, 1, 9);
}

// SetDIBitsToDevice(hdc, x, y, w, h, sx, sy, start, lines, bits, info, usage)
WIN32_IMPORT(gdi32, SetDIBitsToDevice) {
    uint32_t info = ARG32(10);
    int32_t height = (int32_t)recomp_read32(info + 8);
    Dib d = { .used = true, .bits = ARG32(9), .width = (int32_t)recomp_read32(info + 4),
              .height = height < 0 ? -height : height, .bpp = recomp_read16(info + 14),
              .bottom_up = height > 0 };
    d.stride = (((uint32_t)d.width * d.bpp + 31) / 32) * 4;
    read_masks(&d, info);
    pthread_mutex_lock(&g_gdi_lock);
    blit_to_frame(&d, (int32_t)ARG32(1), (int32_t)ARG32(2), (int32_t)ARG32(3), (int32_t)ARG32(4),
                  (int32_t)ARG32(5), (int32_t)ARG32(6));
    present_locked();
    pthread_mutex_unlock(&g_gdi_lock);
    return_stdcall(cpu, ARG32(8), 12);
}
