#ifndef EC_FRAMEGEN_H
#define EC_FRAMEGEN_H

/*
 * ec_framegen — Native GPU Optical Flow Frame Generation (Option B1, SDL_gpu Compute).
 *
 * Host-presentation only: caches the 60 Hz guest render output (B+ / Modo C / Shaders)
 * per tick and synthesizes fractional subframes via bidirectional coarse-to-fine
 * optical flow + occlusion-aware warping across D3D12 (DXIL), Vulkan (SPIR-V),
 * and Metal (MSL) without touching guest WRAM, determinism, or audio.
 */

#include <stdint.h>

struct SDL_Renderer;
struct SDL_Texture;

typedef enum EcFramegenMode {
    EC_FRAMEGEN_VDP  = 0,
    EC_FRAMEGEN_FLOW = 1
} EcFramegenMode;

/* Mode configuration (CLI > EC_FRAMEGEN env > settings.ini). Default: EC_FRAMEGEN_FLOW. */
void           ec_framegen_set_mode(EcFramegenMode mode);
int            ec_framegen_set_mode_str_checked(const char *mode);
EcFramegenMode ec_framegen_get_mode(void);
int            ec_framegen_want_flow(void);
int            ec_framegen_is_gpu_failed(void);
void           ec_framegen_notify_no_gpu(void);

/* Enable/disable via presentation_configure(presentation_rate != 0). */
void ec_framegen_configure(int enabled);

/* Notify completed guest tick and fractional subframe phase from ec_video. */
void ec_framegen_on_tick(uint16_t state_id, int is_arena, int display_on,
                         int paused, int cram_cut);
void ec_framegen_set_phase(double phase);
void ec_framegen_reset(void);

/* 1 if the current tick's base frame has not yet been ingested (run B+/Modo C/Shaders);
 * 0 on subsequent fractional subframes of the same tick (warp only). */
int ec_framegen_needs_base_render(void);

/* Execute or reuse optical flow synthesis on `renderer`.
 * `base_tex` may be NULL on cached fractional subframes or raw native output.
 * Returns borrowed SDL_Texture* for presentation, or NULL to fall back cleanly. */
struct SDL_Texture *ec_framegen_process(struct SDL_Renderer *renderer,
                                        struct SDL_Texture *base_tex,
                                        const uint32_t *argb,
                                        int width, int height, int stride_px);

void ec_framegen_destroy(void);

#endif /* EC_FRAMEGEN_H */
