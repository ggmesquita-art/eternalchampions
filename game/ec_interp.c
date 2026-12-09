/*
 * ec_interp.c — Native host-only VDP presentation interpolation (I1, I2, I3).
 *
 * Double-buffers VDP state per guest tick (<= 0.1 ms capture), detects scene cuts
 * and oscillatory camera shake, modularly interpolates per-line H-scroll/V-scroll
 * and widescreen viewport/parallax, and tracks SAT sprites/metasprites with
 * phase < 0.5 art selection and 30 Hz flicker protection.
 */

#include "ec_interp.h"
#include "ec_hud_names.h"
#include "ec_pause.h"
#include "genesis_dac.h"
#include "genesis_runtime.h"
#include "genesis_vdp.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EC_INTERP_HEIGHT      224
#define EC_INTERP_MAX_SPR     80
#define EC_INTERP_STATE_MAGIC 0x45434931u /* "ECI1" */

typedef struct {
    int16_t  ox0;
    int16_t  y;
    uint16_t tile;
    uint16_t objid;
    uint16_t actor;
    int16_t  anchor_x;
    int16_t  anchor_y;
    uint8_t  hsz;
    uint8_t  vsz;
    uint8_t  pal;
    uint8_t  pri;
    uint8_t  hf;
    uint8_t  vf;
    uint8_t  link;
    uint8_t  is_hud;
    uint8_t  is_mask;
} EcInterpSatEntry;

typedef struct {
    int      valid;
    int      width;
    int      native_w;
    int      height;
    uint16_t state_id;
    int      is_arena;
    int      ws_active;
    int      force_ok;
    int      had_display;
    int      last_floor_line;
    int      left;
    int      x0;
    uint8_t  reg[GVDP_NUM_REGISTERS];
    uint16_t cram[GVDP_CRAM_ENTRIES];
    uint16_t vsram[GVDP_VSRAM_ENTRIES];
    uint8_t  vram[GVDP_VRAM_SIZE];
    uint8_t  wram[65536];
    int16_t  hs_a[EC_INTERP_HEIGHT];
    int16_t  hs_b[EC_INTERP_HEIGHT];
    uint8_t  bg_line[EC_INTERP_HEIGHT];
    EcInterpSatEntry sat[EC_INTERP_MAX_SPR];
    int              sat_n;
    EcInterpLayer    layers[EC_INTERP_LAYER_MAX];
    int              nlayers;
    EcInterpExtra    extras[EC_INTERP_EXTRA_MAX];
    int              nextras;
    int              capture_open;
    uint64_t         capture_accum;
} EcInterpSnap;

typedef struct {
    uint32_t magic;
    uint32_t generation;
    int32_t  prev_dx;
    int32_t  prev_dy;
} EcInterpSavedState;

static int           s_enabled = 0;
static EcInterpSnap *s_snaps[2] = { NULL, NULL }; /* [0] = prev, [1] = curr */
static uint32_t      s_gen = 0;
static int           s_fractional_subframe = 0;

/* Screen-shake oscillation tracking across ticks */
static int           s_prev_cam_dx = 0;
static int           s_prev_cam_dy = 0;
static int           s_shake_hold = 0;

/* Capture & interpolation telemetry */
static uint64_t      s_cap_ticks = 0;
static double        s_cap_sum_ms = 0.0;
static double        s_cap_max_ms = 0.0;
static uint64_t      s_interp_calls = 0;
static uint64_t      s_interp_hits = 0;
static uint64_t      s_interp_cuts = 0;
static uint64_t      s_tick_gen = 0;

static inline uint16_t vram16(const uint8_t *vram, uint16_t addr)
{
    uint16_t a0 = (uint16_t)(addr & 0xFFFEu);
    return (uint16_t)(((uint16_t)vram[a0] << 8) | vram[(uint16_t)(a0 + 1u)]);
}

static inline uint16_t snap_mem16(const EcInterpSnap *s, uint32_t addr)
{
    uint32_t a = addr & 0xFFFFFFu;
    if (a < 0x3FFFE0u)
        return (uint16_t)(((uint16_t)g_rom[a] << 8) | g_rom[a + 1u]);
    if (a >= 0xFF0000u)
        return (uint16_t)(((uint16_t)s->wram[a & 0xFFFFu] << 8) | s->wram[(a + 1u) & 0xFFFFu]);
    return 0u;
}

static inline uint32_t snap_mem32(const EcInterpSnap *s, uint32_t addr)
{
    return ((uint32_t)snap_mem16(s, addr) << 16) | (uint32_t)snap_mem16(s, addr + 2u);
}

static inline uint16_t layer_w(const EcInterpLayer *L, unsigned off)
{
    return (uint16_t)(((uint16_t)L->raw[off] << 8) | L->raw[off + 1u]);
}

static inline uint32_t layer_l(const EcInterpLayer *L, unsigned off)
{
    return ((uint32_t)layer_w(L, off) << 16) | (uint32_t)layer_w(L, off + 2u);
}

static inline int plane_tiles(unsigned code2)
{
    switch (code2 & 0x3u) {
    case 0: return 32;
    case 1: return 64;
    case 3: return 128;
    default: return 32;
    }
}

static inline int mod_delta(int prev_v, int curr_v, int period)
{
    int half = period / 2;
    int mask = period - 1;
    return ((curr_v - prev_v + half) & mask) - half;
}

static int64_t floor_div64(int64_t a, int64_t b)
{
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

static int ensure_snaps(void)
{
    if (!s_snaps[0])
        s_snaps[0] = (EcInterpSnap *)calloc(1, sizeof(EcInterpSnap));
    if (!s_snaps[1])
        s_snaps[1] = (EcInterpSnap *)calloc(1, sizeof(EcInterpSnap));
    return s_snaps[0] != NULL && s_snaps[1] != NULL;
}

void ec_interp_reset(void)
{
    if (s_snaps[0]) s_snaps[0]->valid = 0;
    if (s_snaps[1]) {
        s_snaps[1]->valid = 0;
        s_snaps[1]->capture_open = 0;
    }
    s_prev_cam_dx = 0;
    s_prev_cam_dy = 0;
    s_shake_hold = 0;
    s_fractional_subframe = 0;
    ++s_gen;
}

void ec_interp_configure(int enabled)
{
    int on = enabled ? 1 : 0;
    if (on != s_enabled) {
        s_enabled = on;
        if (on)
            (void)ensure_snaps();
        ec_interp_reset();
    }
}

int ec_interp_is_enabled(void)
{
    return s_enabled;
}

int ec_interp_is_fractional_subframe(void)
{
    return s_fractional_subframe;
}

static int snap_layer_edge_comp(const EcInterpLayer *L, int dx, int hs)
{
    if (dx == 0)
        return 0;
    switch (L->raw[0x26u]) {
    case 0x04:
        return -dx;
    case 0x14:
        return dx;
    case 0x0C: {
        int64_t fac = (int64_t)(int16_t)layer_w(L, 0x28u);
        int64_t e   = (int64_t)(int32_t)layer_l(L, 0x0Eu);
        int64_t ev  = e - (int64_t)dx * fac * 16;
        int ideal_v = (int)floor_div64(ev, 65536);
        if (hs < 0)
            return ideal_v - (int)floor_div64(e, 65536);
        int cam    = -(int)(int16_t)layer_w(L, 0x1Au);
        int base   = (int)(layer_w(L, 0x04u) & 0x1FFu);
        int actual = -hs - cam - base;
        int c      = ideal_v - actual;
        return ((c + 512) & 0x3FF) - 512;
    }
    default:
        return 0;
    }
}

static int snap_plane_edge_comp(const EcInterpSnap *s, uint16_t pl, int line, int dx, int hs)
{
    if (dx == 0 || !s->ws_active)
        return 0;
    int comp = 0;
    for (int li = 0; li < s->nlayers; ++li) {
        const EcInterpLayer *L = &s->layers[li];
        if (layer_w(L, 0x2Eu) != pl) continue;
        if ((L->raw[0x30u] & 0x08u) == 0u) continue;
        int s1C = (int)(int16_t)layer_w(L, 0x1Cu);
        int hA  = (int)(int16_t)layer_w(L, 0x0Au);
        if (line < s1C || line >= s1C + hA) continue;
        if (layer_l(L, 0x36u) != 0u) {
            comp = 0;
            continue;
        }
        comp = snap_layer_edge_comp(L, dx, hs);
    }
    return comp;
}

static int snap_layer_addr_edge_comp(const EcInterpSnap *s, uint16_t addr, int dx)
{
    if (dx == 0 || addr == 0u || !s->ws_active)
        return 0;
    for (int li = 0; li < s->nlayers; ++li) {
        const EcInterpLayer *L = &s->layers[li];
        if (L->addr == addr)
            return (layer_l(L, 0x36u) != 0u) ? 0 : snap_layer_edge_comp(L, dx, -1);
    }
    return 0;
}

static void capture_sat(EcInterpSnap *s, const EcInterpFrameCtx *ctx)
{
    s->sat_n = 0;
    int h40 = (s->reg[12] & 0x81u) != 0;
    int im2 = (s->reg[12] & 0x06u) == 0x06u;
    int max_sprites = h40 ? 80 : 64;
    uint16_t sat = (uint16_t)((s->reg[5] & 0x7Fu) << 9);

    int link = 0;
    for (int n = 0; n < max_sprites && s->sat_n < EC_INTERP_MAX_SPR; ++n) {
        uint16_t e    = (uint16_t)(sat + link * 8);
        uint16_t w0   = vram16(s->vram, e);
        uint16_t w1   = vram16(s->vram, (uint16_t)(e + 2));
        uint16_t attr = vram16(s->vram, (uint16_t)(e + 4));
        uint16_t w3   = vram16(s->vram, (uint16_t)(e + 6));
        if (w0 == 0 && w1 == 0 && attr == 0 && w3 == 0)
            break;

        int is_mask = ((w3 & 0x3FFu) == 0u);
        int y       = (int)(w0 & 0x3FFu) - (im2 ? 256 : 128);
        int sx0     = (int)(int16_t)w3 - 128;
        int is_hud  = (ctx && ctx->sat_is_hud) ? (ctx->sat_is_hud[link] != 0) : (y < 40);
        int xadj    = (ctx && ctx->sat_xadj && s->ws_active) ? (int)ctx->sat_xadj[link] : 0;
        int base_x  = s->ws_active ? (is_hud ? s->left : (s->x0 - xadj)) : 0;

        EcInterpSatEntry *se = &s->sat[s->sat_n++];
        uint8_t sz  = (uint8_t)(w1 >> 8);
        se->ox0      = is_mask ? (int16_t)0 : (int16_t)(base_x + sx0);
        se->y        = (int16_t)y;
        se->tile     = (uint16_t)(attr & 0x07FFu);
        se->objid    = (ctx && ctx->sat_objid) ? ctx->sat_objid[link] : 0u;
        se->actor    = (ctx && ctx->sat_actor && !is_hud && !is_mask) ? ctx->sat_actor[link] : 0u;
        se->anchor_x = (int16_t)(base_x + ((ctx && ctx->sat_ax) ? (int)ctx->sat_ax[link] : 0));
        se->anchor_y = (ctx && ctx->sat_ay) ? ctx->sat_ay[link] : 0;
        se->hsz      = (uint8_t)(((sz >> 2) & 3u) + 1u);
        se->vsz     = (uint8_t)((sz & 3u) + 1u);
        se->pal     = (uint8_t)((attr >> 13) & 3u);
        se->pri     = (uint8_t)((attr & 0x8000u) != 0);
        se->hf      = (uint8_t)((attr & 0x0800u) != 0);
        se->vf      = (uint8_t)((attr & 0x1000u) != 0);
        se->link    = (uint8_t)link;
        se->is_hud  = (uint8_t)is_hud;
        se->is_mask = (uint8_t)is_mask;

        int next = (int)(w1 & 0x7Fu);
        if (next == 0 || next >= max_sprites)
            break;
        link = next;
    }
}

void ec_interp_capture_line(const struct GVDP *vdp, int line,
                            int width, int native_w,
                            const struct GVDPRasterRow *raster,
                            const EcInterpFrameCtx *ctx)
{
    (void)raster;
    if (!s_enabled || !vdp || line < 0 || line >= EC_INTERP_HEIGHT)
        return;
    if (!ensure_snaps())
        return;

    uint64_t call_t0 = SDL_GetPerformanceCounter();

    if (line == 0) {
        /* Rotate prev <- curr only when curr is a completed frame of matching mode */
        if (s_snaps[1]->valid) {
            EcInterpSnap *tmp = s_snaps[0];
            s_snaps[0] = s_snaps[1];
            s_snaps[1] = tmp;
        }
        EcInterpSnap *c = s_snaps[1];
        c->valid = 0;
        c->capture_open = 1;
        c->capture_accum = 0;
        c->width = width;
        c->native_w = native_w;
        c->height = EC_INTERP_HEIGHT;
        c->state_id = ctx ? ctx->state_id : 0u;
        c->is_arena = ctx ? ctx->is_arena : 0;
        c->ws_active = ctx ? ctx->ws_active : 0;
        c->force_ok = ctx ? ctx->force_ok : 0;
        c->had_display = ctx ? ctx->frame_had_display : ((vdp->reg[1] & 0x40u) != 0);
        c->last_floor_line = ctx ? ctx->last_floor_line : 215;
        c->left = ctx ? ctx->left : 0;
        c->x0 = ctx ? ctx->x0 : 0;

        memcpy(c->reg, vdp->reg, sizeof(c->reg));
        memcpy(c->cram, vdp->cram, sizeof(c->cram));
        memcpy(c->vsram, vdp->vsram, sizeof(c->vsram));
        memcpy(c->vram, vdp->vram, sizeof(c->vram));
        memcpy(c->wram, g_ram, sizeof(c->wram));

        c->nlayers = (ctx && ctx->layers && ctx->nlayers > 0)
            ? (ctx->nlayers > EC_INTERP_LAYER_MAX ? EC_INTERP_LAYER_MAX : ctx->nlayers) : 0;
        if (c->nlayers > 0)
            memcpy(c->layers, ctx->layers, (size_t)c->nlayers * sizeof(EcInterpLayer));

        c->nextras = (ctx && ctx->extras && ctx->nextras > 0)
            ? (ctx->nextras > EC_INTERP_EXTRA_MAX ? EC_INTERP_EXTRA_MAX : ctx->nextras) : 0;
        if (c->nextras > 0)
            memcpy(c->extras, ctx->extras, (size_t)c->nextras * sizeof(EcInterpExtra));

        capture_sat(c, ctx);
    }

    EcInterpSnap *c = s_snaps[1];
    if (!c->capture_open)
        return;

    /* Per-line H-scroll capture (preserves line-scroll and $D84E+$36 floor scroll) */
    int im2    = (vdp->reg[12] & 0x06u) == 0x06u;
    int rline  = im2 ? (line >> 1) : line;
    uint16_t hbase = (uint16_t)((vdp->reg[13] & 0x3Fu) << 10);
    int hmode  = vdp->reg[11] & 0x03;
    int hidx   = (hmode == 0) ? 0 : (hmode == 2) ? (rline & ~7) : rline;
    int hs_a   = (int)(vram16(vdp->vram, (uint16_t)(hbase + hidx * 4 + 0)) & 0x3FFu);
    int hs_b   = (int)(vram16(vdp->vram, (uint16_t)(hbase + hidx * 4 + 2)) & 0x3FFu);
    int dx     = c->ws_active ? (c->x0 - c->left) : 0;
    c->hs_a[line] = (int16_t)((hs_a - snap_plane_edge_comp(c, 0u, line, dx, hs_a)) & 0x3FF);
    c->hs_b[line] = (int16_t)((hs_b - snap_plane_edge_comp(c, 2u, line, dx, hs_b)) & 0x3FF);
    c->bg_line[line] = (uint8_t)line;
    if (ctx && c->ws_active && line >= 216 && c->had_display && c->force_ok) {
        c->last_floor_line = ctx->last_floor_line;
    }

    c->capture_accum += (SDL_GetPerformanceCounter() - call_t0);

    if (line == EC_INTERP_HEIGHT - 1) {
        c->valid = 1;
        c->capture_open = 0;

        /* Update camera shake / delta state once per guest tick */
        if (s_snaps[0]->valid && s_snaps[0]->is_arena && c->is_arena &&
            s_snaps[0]->state_id == c->state_id) {
            int dx_m = mod_delta(s_snaps[0]->hs_a[112], c->hs_a[112], 1024);
            int dy_m = mod_delta((int)(c->vsram[0] & 0x3FFu), (int)(s_snaps[0]->vsram[0] & 0x3FFu), 1024);
            dy_m = -dy_m;
            if (((s_prev_cam_dx > 1 && dx_m < -1) || (s_prev_cam_dx < -1 && dx_m > 1)) ||
                ((s_prev_cam_dy > 1 && dy_m < -1) || (s_prev_cam_dy < -1 && dy_m > 1))) {
                s_shake_hold = 3;
            } else if (s_shake_hold > 0) {
                --s_shake_hold;
            }
            s_prev_cam_dx = dx_m;
            s_prev_cam_dy = dy_m;
        } else {
            s_prev_cam_dx = 0;
            s_prev_cam_dy = 0;
            s_shake_hold = 0;
        }

        double freq = (double)SDL_GetPerformanceFrequency();
        double ms = (freq > 0.0) ? ((double)c->capture_accum * 1000.0 / freq) : 0.0;
        ++s_cap_ticks;
        s_cap_sum_ms += ms;
        if (ms > s_cap_max_ms) s_cap_max_ms = ms;
        ++s_tick_gen;
    }
}

/* ---- Lookup / Rasterizer helpers ---------------------------------------- */

static uint16_t snap_lookup_layer_tile(const EcInterpSnap *s, uint16_t pl,
                                       int line, int sx, int hs, uint16_t cur_e)
{
    if (!s->ws_active)
        return cur_e;
    for (int li = 0; li < s->nlayers; ++li) {
        const EcInterpLayer *L = &s->layers[li];
        if (layer_w(L, 0x2Eu) != pl) continue;
        uint8_t fl = L->raw[0x30u];
        if ((fl & 0x06u) == 0u) continue;
        int s1C = (int)(int16_t)layer_w(L, 0x1Cu);
        int hA  = (int)(int16_t)layer_w(L, 0x0Au);
        if (line < s1C || line >= s1C + hA) continue;

        int x4  = (int)(int16_t)layer_w(L, 0x04u);
        int eE  = (int)(int16_t)layer_w(L, 0x0Eu);
        int e12 = (int)(int16_t)layer_w(L, 0x12u);
        int s1A = (int)(int16_t)layer_w(L, 0x1Au);
        int c0  = (int)(int16_t)layer_w(L, 0x1Eu);

        int base_x0 = eE - s1A;
        int hs_x0   = ((-hs) - x4) & 0x3FF;
        int diff_x0 = ((hs_x0 - base_x0 + 512) & 0x3FF) - 512;
        int lx      = base_x0 + diff_x0 + sx;
        int ly      = (e12 - s1C) + line;
        if (ly < 0) return cur_e;

        int l_tc   = lx >> 3;
        int l_tr   = ly >> 3;
        int mt_col = l_tc >> 2;
        int mt_row = l_tr >> 2;

        int is_hstream = ((fl & 0x22u) == 0x02u);
        int margin_px  = (sx < 0 || sx >= s->native_w);
        int out_of_win = (c0 != 0x4FFF && (mt_col < c0 || mt_col > c0 + 10));
        if (cur_e != 0x809Cu && !(is_hstream && (out_of_win || margin_px)))
            return cur_e;
        if (!L->slot_ok || L->a1 == 0u || L->a0 == 0u)
            return cur_e;

        uint16_t mask32 = layer_w(L, 0x32u);
        uint16_t mask34 = layer_w(L, 0x34u);
        uint16_t mc     = snap_mem16(s, L->a1);
        uint16_t mr     = snap_mem16(s, L->a1 + 2u);
        uint16_t fb     = snap_mem16(s, L->a1 + 4u);
        uint32_t a2     = snap_mem32(s, L->a1 + 8u);
        if (a2 == 0u) return cur_e;

        uint16_t mc_idx = (uint16_t)mt_col & mask32;
        uint16_t mr_idx = (uint16_t)mt_row & mask34;
        uint16_t mt_idx = fb;
        if (mr_idx <= mr && mc_idx <= mc) {
            uint32_t rptr = snap_mem32(s, L->a1 + 12u + (uint32_t)mr_idx * 4u);
            if (rptr != 0u)
                mt_idx = snap_mem16(s, rptr + (uint32_t)mc_idx * 2u);
        }

        int sub_c = l_tc & 3;
        int sub_r = l_tr & 3;
        int16_t d1_off = (int16_t)(uint16_t)(((mt_idx << 5) + (sub_r << 3) + (sub_c << 1)) & 0xFFFFu);
        uint32_t tile_addr = (uint32_t)((int32_t)a2 + (int32_t)d1_off);
        return (uint16_t)(snap_mem16(s, tile_addr) + L->d5);
    }
    return cur_e;
}

static void fetch_plane_pixel(const EcInterpSnap *s, uint16_t base, uint16_t pl,
                              int line, int sx, int hs, int wt, int ht,
                              int px, int py,
                              uint8_t *idx, int *opaque, int *hi)
{
    int wpx = wt * 8;
    int hpx = ht * 8;
    px &= (wpx - 1);
    py &= (hpx - 1);

    uint16_t nt  = (uint16_t)(base + (uint16_t)(((py >> 3) * wt + (px >> 3)) * 2));
    uint16_t raw = vram16(s->vram, nt);
    uint16_t e   = snap_lookup_layer_tile(s, pl, line, sx, hs, raw);
    int ti = e & 0x07FF;
    int fx = px & 7;
    int fy = py & 7;
    if (e & 0x0800u) fx ^= 7;
    if (e & 0x1000u) fy ^= 7;

    uint16_t pa  = (uint16_t)(ti * 32 + fy * 4 + (fx >> 1));
    uint8_t byte = s->vram[pa];
    int nib      = (fx & 1) ? (byte & 0x0F) : (byte >> 4);
    *opaque = (nib != 0);
    *hi     = (e & 0x8000u) != 0;
    *idx    = (uint8_t)(((e >> 13) & 3u) * 16u + (unsigned)nib);
}

static void fetch_window_pixel(const EcInterpSnap *s, uint16_t base_w, int win_wt, int ht,
                               int px, int py, uint8_t *idx, int *opaque, int *hi)
{
    int wpx = win_wt * 8;
    int hpx = ht * 8;
    px &= (wpx - 1);
    py &= (hpx - 1);

    uint16_t nt = (uint16_t)(base_w + (uint16_t)(((py >> 3) * win_wt + (px >> 3)) * 2));
    uint16_t e  = vram16(s->vram, nt);
    int ti = e & 0x07FF;
    int fx = px & 7;
    int fy = py & 7;
    if (e & 0x0800u) fx ^= 7;
    if (e & 0x1000u) fy ^= 7;

    uint16_t pa  = (uint16_t)(ti * 32 + fy * 4 + (fx >> 1));
    uint8_t byte = s->vram[pa];
    int nib      = (fx & 1) ? (byte & 0x0F) : (byte >> 4);
    *opaque = (nib != 0);
    *hi     = (e & 0x8000u) != 0;
    *idx    = (uint8_t)(((e >> 13) & 3u) * 16u + (unsigned)nib);
}

typedef struct {
    int16_t  ox0;
    int16_t  y;
    uint16_t tile;
    uint16_t objid;
    uint16_t actor;
    int16_t  anchor_x;
    int16_t  anchor_y;
    uint8_t  hsz;
    uint8_t  vsz;
    uint8_t  pal;
    uint8_t  pri;
    uint8_t  hf;
    uint8_t  vf;
    uint8_t  link;
    uint8_t  is_mask;
} InterpDrawSpr;

/* Translates every SAT sub-sprite of a rigid 68K actor struct (`actor` == a0)
 * by the exact same delta `(dx, dy)` between `prev` and `curr`, preventing any
 * limb/piece tearing across animation pose transitions. */
static int build_interpolated_sprites(const EcInterpSnap *prev, const EcInterpSnap *curr,
                                      double phase, InterpDrawSpr *out_list)
{
    int use_prev = (phase < 0.5);
    const EcInterpSnap *art   = use_prev ? prev : curr;
    const EcInterpSnap *other = use_prev ? curr : prev;
    double t = use_prev ? phase : (phase - 1.0);

    int an = art->sat_n;
    int on = other->sat_n;
    for (int i = 0; i < an; ++i) {
        const EcInterpSatEntry *s = &art->sat[i];
        InterpDrawSpr *ds = &out_list[i];
        ds->tile    = s->tile;
        ds->objid   = s->objid;
        ds->hsz     = s->hsz;
        ds->vsz     = s->vsz;
        ds->pal     = s->pal;
        ds->pri     = s->pri;
        ds->hf      = s->hf;
        ds->vf      = s->vf;
        ds->link    = s->link;
        ds->is_mask = s->is_mask;

        int shift_x = 0;
        int shift_y = 0;
        if (!s->is_hud && !s->is_mask && s->actor != 0u) {
            for (int j = 0; j < on; ++j) {
                const EcInterpSatEntry *o = &other->sat[j];
                if (o->is_hud || o->is_mask)
                    continue;
                if (o->actor == s->actor && o->objid == s->objid) {
                    int dx = use_prev
                        ? ((int)o->anchor_x - (int)s->anchor_x)
                        : ((int)s->anchor_x - (int)o->anchor_x);
                    int dy = use_prev
                        ? ((int)o->anchor_y - (int)s->anchor_y)
                        : ((int)s->anchor_y - (int)o->anchor_y);
                    if (abs(dx) <= 48 && abs(dy) <= 48) {
                        shift_x = (int)lround((double)dx * t);
                        shift_y = (int)lround((double)dy * t);
                    }
                    break;
                }
            }
        }
        ds->ox0 = (int16_t)(s->ox0 + shift_x);
        ds->y   = (int16_t)(s->y   + shift_y);
    }
    return an;
}

typedef struct {
    uint8_t  idx[GVDP_MAX_WIDTH];
    uint8_t  op[GVDP_MAX_WIDTH];
    uint8_t  hi[GVDP_MAX_WIDTH];
    uint8_t  sh[GVDP_MAX_WIDTH];
    uint8_t  hl[GVDP_MAX_WIDTH];
    uint16_t objid[GVDP_MAX_WIDTH];
} InterpLineSprites;

static void eval_sprite_span(const EcInterpSnap *art, int line,
                             int ox0, int y, int hsz, int vsz,
                             uint16_t tile, int pal, int pri, int hf, int vf,
                             uint16_t objid, int width, int sh_mode,
                             int margin_only, int x0, int native_w,
                             uint8_t *drawn, InterpLineSprites *ms)
{
    int height = vsz * 8;
    if (!(line >= y && line < y + height))
        return;
    int spr_w = hsz * 8;
    int ox1 = ox0 + spr_w;
    if (!(ox1 > 0 && ox0 < width))
        return;

    int iy    = vf ? (height - 1 - (line - y)) : (line - y);
    int celly = iy >> 3;
    int fy    = iy & 7;

    for (int lx = 0; lx < spr_w; ++lx) {
        int ox = ox0 + lx;
        if (ox < 0 || ox >= width) continue;
        if (margin_only && ox >= x0 && ox < x0 + native_w) continue;
        if (drawn[ox]) continue;

        int ix     = hf ? (spr_w - 1 - lx) : lx;
        int cellx  = ix >> 3;
        int fx     = ix & 7;
        int tileno = (int)((tile + cellx * vsz + celly) & 0x07FFu);
        uint16_t pa  = (uint16_t)(tileno * 32 + fy * 4 + (fx >> 1));
        uint8_t byte = art->vram[pa];
        int nib      = (fx & 1) ? (byte & 0x0F) : (byte >> 4);
        if (nib == 0) continue;

        drawn[ox] = 1;
        if (sh_mode && pal == 3 && nib == 14) {
            ms->hl[ox] = 1;
            ms->hi[ox] = (uint8_t)pri;
        } else if (sh_mode && pal == 3 && nib == 15) {
            ms->sh[ox] = 1;
            ms->hi[ox] = (uint8_t)pri;
        } else {
            ms->idx[ox]   = (uint8_t)(pal * 16 + nib);
            ms->op[ox]    = 1;
            ms->hi[ox]    = (uint8_t)pri;
            ms->objid[ox] = objid;
        }
    }
}

static void eval_extra_sprite(const EcInterpSnap *art, const EcInterpExtra *ex,
                              int line, int x0, int cam_dx_x0, int width,
                              int native_w, int sh_mode,
                              uint8_t *drawn, InterpLineSprites *ms)
{
    int y    = (int)(ex->y & 0x3FF) - 128;
    int sx0  = (int)ex->x - 128;
    int xadj = snap_layer_addr_edge_comp(art, ex->layer, (art->x0 - art->left)) + cam_dx_x0;
    int ox0  = (x0 - xadj) + sx0;
    uint8_t sz = (uint8_t)(ex->szw >> 8);
    eval_sprite_span(art, line, ox0, y,
                     ((sz >> 2) & 3) + 1, (sz & 3) + 1,
                     (uint16_t)(ex->attr & 0x07FFu),
                     (int)((ex->attr >> 13) & 3u),
                     (ex->attr & 0x8000u) != 0,
                     (ex->attr & 0x0800u) != 0,
                     (ex->attr & 0x1000u) != 0,
                     0u, width, sh_mode, 1, x0, native_w, drawn, ms);
}

static void eval_line_sprites(const EcInterpSnap *art, const InterpDrawSpr *sprs, int nspr,
                              int line, int x0, int cam_dx_x0, InterpLineSprites *ms)
{
    memset(ms, 0, sizeof(*ms));
    int width    = art->width;
    int native_w = art->native_w;
    int sh_mode  = (art->reg[12] & 0x08u) != 0;

    uint8_t drawn[GVDP_MAX_WIDTH];
    memset(drawn, 0, (size_t)width);

    int ex = 0;
    int any_nonzero_x = 0;
    for (int i = 0; i < nspr; ++i) {
        const InterpDrawSpr *s = &sprs[i];
        if (art->ws_active) {
            for (; ex < art->nextras && art->extras[ex].ord <= (uint16_t)s->link; ++ex)
                eval_extra_sprite(art, &art->extras[ex], line, x0, cam_dx_x0,
                                  width, native_w, sh_mode, drawn, ms);
        }
        int height = (int)s->vsz * 8;
        if (line >= s->y && line < s->y + height) {
            if (s->is_mask) {
                if (any_nonzero_x)
                    break;
                continue;
            }
            any_nonzero_x = 1;
            eval_sprite_span(art, line, s->ox0, s->y, s->hsz, s->vsz,
                             s->tile, s->pal, s->pri, s->hf, s->vf,
                             s->objid, width, sh_mode, 0, x0, native_w, drawn, ms);
        }
    }

    if (art->ws_active) {
        for (; ex < art->nextras; ++ex)
            eval_extra_sprite(art, &art->extras[ex], line, x0, cam_dx_x0,
                              width, native_w, sh_mode, drawn, ms);
    }
}

static int check_discontinuity(const EcInterpSnap *prev, const EcInterpSnap *curr,
                               int *out_line_cuts)
{
    if (!prev || !curr || !prev->valid || !curr->valid)
        return 1;
    if (prev->width != curr->width || prev->native_w != curr->native_w ||
        prev->height != EC_INTERP_HEIGHT || curr->height != EC_INTERP_HEIGHT)
        return 1;
    if (!prev->is_arena || !curr->is_arena || prev->state_id != curr->state_id)
        return 1;
    if ((prev->reg[1] & 0x40u) == 0u || (curr->reg[1] & 0x40u) == 0u)
        return 1;
    if ((prev->reg[12] & 0x06u) == 0x06u || (curr->reg[12] & 0x06u) == 0x06u)
        return 1;

    if (prev->reg[2] != curr->reg[2] || prev->reg[4] != curr->reg[4] ||
        prev->reg[16] != curr->reg[16] ||
        (prev->reg[11] & 0x07u) != (curr->reg[11] & 0x07u) ||
        (prev->reg[12] & 0x89u) != (curr->reg[12] & 0x89u) ||
        prev->reg[17] != curr->reg[17] || prev->reg[18] != curr->reg[18])
        return 1;

    if (prev->ws_active != curr->ws_active || abs(curr->x0 - prev->x0) > 32)
        return 1;

    /* Global fade/flash cut (>40 CRAM colors jumping significantly) */
    int cram_jumps = 0;
    for (int i = 0; i < GVDP_CRAM_ENTRIES; ++i) {
        uint16_t a = prev->cram[i], b = curr->cram[i];
        int dr = abs((int)(a & 0xE) - (int)(b & 0xE));
        int dg = abs((int)((a >> 4) & 0xE) - (int)((b >> 4) & 0xE));
        int db = abs((int)((a >> 8) & 0xE) - (int)((b >> 8) & 0xE));
        if (dr > 4 || dg > 4 || db > 4)
            ++cram_jumps;
    }
    if (cram_jumps > 40)
        return 1;

    int line_cuts = 0;
    for (int y = 0; y < EC_INTERP_HEIGHT; ++y) {
        int da = mod_delta(prev->hs_a[y], curr->hs_a[y], 1024);
        int db = mod_delta(prev->hs_b[y], curr->hs_b[y], 1024);
        if (abs(da) > 32 || abs(db) > 32)
            ++line_cuts;
    }
    if (out_line_cuts) *out_line_cuts = line_cuts;
    return line_cuts > 16;
}

int ec_interp_render(double phase, uint32_t *out, int stride, int height)
{
    if (!s_enabled || !out || height != EC_INTERP_HEIGHT || stride <= 0) {
        s_fractional_subframe = 0;
        return 0;
    }
    if (phase <= 0.0) phase = 0.0;
    if (phase >= 1.0) phase = 1.0;

    ++s_interp_calls;
    EcInterpSnap *prev = s_snaps[0];
    EcInterpSnap *curr = s_snaps[1];

    int line_cuts = 0;
    if (ec_pause_is_active() || check_discontinuity(prev, curr, &line_cuts)) {
        ++s_interp_cuts;
        s_fractional_subframe = 0;
        return 0;
    }
    if (curr->width > stride || curr->width > GVDP_MAX_WIDTH) {
        s_fractional_subframe = 0;
        return 0;
    }

    double cam_phase = (s_shake_hold > 0) ? 1.0 : phase;
    int use_prev_art = (cam_phase < 0.5);
    const EcInterpSnap *art = use_prev_art ? prev : curr;

    int x0_i = prev->ws_active
        ? (prev->x0 + (int)lround((double)(curr->x0 - prev->x0) * cam_phase))
        : 0;
    int cam_dx_x0 = x0_i - art->x0;

    int wt     = plane_tiles(art->reg[16] & 0x03u);
    int ht     = plane_tiles((art->reg[16] >> 4) & 0x03u);
    int hpx    = ht * 8;
    int h40    = (art->reg[12] & 0x81u) != 0;
    int win_wt = h40 ? 64 : 32;
    int sh_mode = (art->reg[12] & 0x08u) != 0;
    uint16_t base_a = (uint16_t)((art->reg[2] & 0x38u) << 10);
    uint16_t base_b = (uint16_t)((art->reg[4] & 0x07u) << 13);
    uint16_t base_w = (uint16_t)((art->reg[3] & (h40 ? 0x3Eu : 0x3Fu)) << 10);
    uint8_t backdrop = (uint8_t)(art->reg[7] & 0x3Fu);

    int vmode_2cell = (art->reg[11] & 0x04u) != 0;
    int va_glob = ((int)(prev->vsram[0] & (hpx - 1)) +
                   (int)lround((double)mod_delta(prev->vsram[0] & (hpx - 1),
                                                curr->vsram[0] & (hpx - 1), hpx) * cam_phase)) & (hpx - 1);
    int vb_glob = ((int)(prev->vsram[1] & (hpx - 1)) +
                   (int)lround((double)mod_delta(prev->vsram[1] & (hpx - 1),
                                                curr->vsram[1] & (hpx - 1), hpx) * cam_phase)) & (hpx - 1);

    unsigned wx        = art->reg[17];
    unsigned wy        = art->reg[18];
    int window_x       = (int)(wx & 0x1Fu) * 16;
    int window_y       = (int)(wy & 0x1Fu) * 8;
    int window_h_right = (wx & 0x80u) != 0;

    InterpDrawSpr sprs[EC_INTERP_MAX_SPR];
    int nspr = build_interpolated_sprites(prev, curr, cam_phase, sprs);

    /* Precompute palette ARGB lookup table for all 64 * 3 levels */
    uint32_t pal_argb[3][64];
    for (int lv = 0; lv < 3; ++lv)
        for (int c = 0; c < 64; ++c)
            pal_argb[lv][c] = genesis_dac_cram_to_argb(art->cram[c], lv);

    int width    = art->width;
    int native_w = art->native_w;

    /* Note: for fractional Mode C handling, any 0 < phase < 1 skips stale HD tiles */
    s_fractional_subframe = (phase > 0.001 && phase < 0.999) ? 1 : 0;

    int last_floor = 215;
    for (int line = 0; line < EC_INTERP_HEIGHT; ++line) {
        uint32_t *row_out = out + (size_t)line * (size_t)stride;
        InterpLineSprites ms;
        eval_line_sprites(art, sprs, nspr, line, x0_i, cam_dx_x0, &ms);

        int bg_line = line;
        int any_plane_opaque = 0;

        for (int pass = 0; pass < 2; ++pass) {
            int da = mod_delta(prev->hs_a[bg_line], curr->hs_a[bg_line], 1024);
            int db = mod_delta(prev->hs_b[bg_line], curr->hs_b[bg_line], 1024);
            int hs_a = (abs(da) <= 32)
                ? ((prev->hs_a[bg_line] + (int)lround((double)da * cam_phase)) & 0x3FF)
                : (use_prev_art ? prev->hs_a[bg_line] : curr->hs_a[bg_line]);
            int hs_b = (abs(db) <= 32)
                ? ((prev->hs_b[bg_line] + (int)lround((double)db * cam_phase)) & 0x3FF)
                : (use_prev_art ? prev->hs_b[bg_line] : curr->hs_b[bg_line]);

            int window_v_in = (wy & 0x80u) ? (bg_line >= window_y) : (bg_line < window_y);

            for (int ox = 0; ox < width; ++ox) {
                int sx = ox - x0_i;
                int va = va_glob;
                int vb = vb_glob;
                if (vmode_2cell) {
                    int xc  = (sx < 0) ? 0 : (sx >= native_w ? native_w - 1 : sx);
                    int col = (xc >> 4) * 2;
                    int pva = prev->vsram[col % GVDP_VSRAM_ENTRIES] & (hpx - 1);
                    int cva = curr->vsram[col % GVDP_VSRAM_ENTRIES] & (hpx - 1);
                    int pvb = prev->vsram[(col + 1) % GVDP_VSRAM_ENTRIES] & (hpx - 1);
                    int cvb = curr->vsram[(col + 1) % GVDP_VSRAM_ENTRIES] & (hpx - 1);
                    va = (pva + (int)lround((double)mod_delta(pva, cva, hpx) * cam_phase)) & (hpx - 1);
                    vb = (pvb + (int)lround((double)mod_delta(pvb, cvb, hpx) * cam_phase)) & (hpx - 1);
                }

                uint8_t idx_a = 0, idx_b = 0;
                int op_a = 0, op_b = 0, hi_a = 0, hi_b = 0;
                int px_a = sx - hs_a, py_a = bg_line + va;
                int px_b = sx - hs_b, py_b = bg_line + vb;
                int window_h_in = window_h_right ? (sx >= window_x) : (sx < window_x);
                if (sx >= 0 && sx < native_w && (window_h_in || window_v_in))
                    fetch_window_pixel(art, base_w, win_wt, ht, sx, bg_line, &idx_a, &op_a, &hi_a);
                else
                    fetch_plane_pixel(art, base_a, 0u, bg_line, sx, hs_a, wt, ht, px_a, py_a, &idx_a, &op_a, &hi_a);
                fetch_plane_pixel(art, base_b, 2u, bg_line, sx, hs_b, wt, ht, px_b, py_b, &idx_b, &op_b, &hi_b);
                if (op_a || op_b)
                    any_plane_opaque = 1;

                uint8_t s_idx = ms.idx[ox];
                int s_op = ms.op[ox] != 0;
                int s_hi = ms.hi[ox] != 0;
                int s_sh = ms.sh[ox] != 0;
                int s_hl = ms.hl[ox] != 0;

                if (s_op && art->state_id == 24u && op_b && ms.objid[ox] == 0x0022u &&
                    (idx_b == 20u || idx_b == 21u || idx_b == 22u || idx_b == 23u || idx_b == 25u))
                    s_op = 0;

                uint8_t cidx = backdrop;
                if      (s_op && s_hi) cidx = s_idx;
                else if (op_a && hi_a) cidx = idx_a;
                else if (op_b && hi_b) cidx = idx_b;
                else if (s_op)         cidx = s_idx;
                else if (op_a)         cidx = idx_a;
                else if (op_b)         cidx = idx_b;

                int level = GENESIS_DAC_NORMAL;
                if (sh_mode) {
                    int plane_hi = (op_a && hi_a) || (op_b && hi_b);
                    int any_hi   = plane_hi || (s_op && s_hi);
                    level = any_hi ? GENESIS_DAC_NORMAL : GENESIS_DAC_SHADOW;
                    if (s_hi || !plane_hi) {
                        if (s_hl)
                            level = (level == GENESIS_DAC_SHADOW) ? GENESIS_DAC_NORMAL : GENESIS_DAC_HIGHLIGHT;
                        else if (s_sh)
                            level = GENESIS_DAC_SHADOW;
                    }
                    if (s_op && cidx == 0x3Eu && level == GENESIS_DAC_SHADOW)
                        level = GENESIS_DAC_NORMAL;
                }

                row_out[ox] = pal_argb[level][cidx & 63u];
            }

            if (pass == 0 && art->ws_active && line >= 200 && any_plane_opaque)
                last_floor = line;
            if (pass == 0 && art->ws_active && line >= 216 && art->had_display && art->force_ok && !any_plane_opaque) {
                int src_line = 2 * last_floor - line;
                if (src_line < 200) src_line = 200;
                if (src_line > last_floor) src_line = last_floor;
                bg_line = src_line;
                continue;
            }
            break;
        }
        ec_hud_names_draw_line_snap(art->wram, art->reg, art->cram, row_out, width, line);
    }

    ++s_interp_hits;
    return 1;
}

size_t ec_interp_state_save(void *dst, size_t capacity)
{
    if (!dst)
        return sizeof(EcInterpSavedState);
    if (capacity < sizeof(EcInterpSavedState))
        return 0;
    EcInterpSavedState st;
    st.magic = EC_INTERP_STATE_MAGIC;
    st.generation = s_gen;
    st.prev_dx = (int32_t)s_prev_cam_dx;
    st.prev_dy = (int32_t)s_prev_cam_dy;
    memcpy(dst, &st, sizeof(st));
    return sizeof(st);
}

int ec_interp_state_load(const void *src, size_t size, int apply)
{
    if (!src || size < sizeof(EcInterpSavedState))
        return 0;
    EcInterpSavedState st;
    memcpy(&st, src, sizeof(st));
    if (st.magic != EC_INTERP_STATE_MAGIC)
        return 0;
    if (apply)
        ec_interp_reset();
    return 1;
}

void ec_interp_destroy(void)
{
    const char *env_stats = getenv("EC_INTERP_STATS");
    if ((s_enabled || (env_stats && env_stats[0] && env_stats[0] != '0')) && s_cap_ticks > 0) {
        double mean_ms = s_cap_sum_ms / (double)s_cap_ticks;
        fprintf(stderr,
                "[EC_INTERP] capture_ticks=%llu mean_ms=%.4f max_ms=%.4f | "
                "calls=%llu hits=%llu cuts=%llu\n",
                (unsigned long long)s_cap_ticks, mean_ms, s_cap_max_ms,
                (unsigned long long)s_interp_calls,
                (unsigned long long)s_interp_hits,
                (unsigned long long)s_interp_cuts);
    }
    free(s_snaps[0]); s_snaps[0] = NULL;
    free(s_snaps[1]); s_snaps[1] = NULL;
    s_cap_ticks = 0;
    s_cap_sum_ms = 0.0;
    s_cap_max_ms = 0.0;
    s_interp_calls = 0;
    s_interp_hits = 0;
    s_interp_cuts = 0;
    s_fractional_subframe = 0;
}
