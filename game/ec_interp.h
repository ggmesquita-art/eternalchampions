#ifndef EC_INTERP_H
#define EC_INTERP_H

/*
 * ec_interp — Host-only VDP presentation interpolation (Trilha I: I1, I2, I3).
 *
 * Captures immutable double-buffered VDP/plane/SAT snapshots per guest tick
 * (prev, curr) and renders fractional subframes at `phase` in [0, 1) for
 * 120/144 Hz monitors without ever touching guest WRAM, RNG, timers, or audio.
 */

#include <stddef.h>
#include <stdint.h>

struct GVDP;
struct GVDPRasterRow;

/* Opaque layer descriptor subset copied on line 0 when widescreen is active
 * so edge metatiles from ROM remain exact during sub-frame panning. */
#define EC_INTERP_LAYER_MAX 32
#define EC_INTERP_LAYER_SZ  0x3Au
#define EC_INTERP_EXTRA_MAX 128

typedef struct {
    uint8_t  raw[EC_INTERP_LAYER_SZ];
    uint32_t a1;
    uint16_t a0;
    uint16_t d5;
    uint16_t addr;
    uint8_t  slot_ok;
} EcInterpLayer;

typedef struct {
    int16_t  x;
    int16_t  y;
    uint16_t szw;
    uint16_t attr;
    uint16_t ord;
    uint16_t layer;
} EcInterpExtra;

typedef struct {
    int      valid;
    uint16_t state_id;
    int      is_arena;
    int      ws_active;
    int      force_ok;
    int      left;
    int      x0;
    const uint8_t  *sat_is_hud;
    const int16_t  *sat_xadj;
    const uint16_t *sat_objid;
    const uint16_t *sat_actor;
    const int16_t  *sat_ax;
    const int16_t  *sat_ay;
    const EcInterpLayer *layers;
    int      nlayers;
    const EcInterpExtra *extras;
    int      nextras;
    int      last_floor_line;
    int      frame_had_display;
} EcInterpFrameCtx;

void ec_interp_configure(int enabled);
int  ec_interp_is_enabled(void);

/* Capture one scanline of the completed guest tick. Thread: main thread only. */
void ec_interp_capture_line(const struct GVDP *vdp, int line,
                            int width, int native_w,
                            const struct GVDPRasterRow *raster,
                            const EcInterpFrameCtx *ctx);

/* Render interpolated frame at `phase` into `out` (`stride` in pixels, `height`==224).
 * Returns 1 if interpolated pixels were written, 0 to fall back to `curr` image. */
int  ec_interp_render(double phase, uint32_t *out, int stride, int height);

/* 1 while the current call to present_gpu is presenting an interpolated fractional subframe
 * (0 < phase < 1) produced by ec_interp_render(), so Mode C skips stale tick tiles. */
int  ec_interp_is_fractional_subframe(void);

void ec_interp_reset(void);
size_t ec_interp_state_save(void *dst, size_t capacity);
int  ec_interp_state_load(const void *src, size_t size, int apply);
void ec_interp_destroy(void);

#endif /* EC_INTERP_H */
