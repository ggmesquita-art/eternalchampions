#ifndef EC_BPLUS_GPU_H
#define EC_BPLUS_GPU_H

#include <stddef.h>
#include <stdint.h>
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EcBplusGpu EcBplusGpu;

typedef struct EcBplusMetrics {
    uint64_t frames;
    uint64_t fallback_frames;
    uint64_t timed_samples;
    double   last_gpu_ms;
    double   p50_gpu_ms;
    double   p99_gpu_ms;
    double   mean_gpu_ms;
    unsigned input_width, input_height;
    unsigned output_width, output_height;
    unsigned scale;
    int      time_elapsed_available;
} EcBplusMetrics;

typedef enum EcBplusDeditherMode {
    EC_BPLUS_DEDITHER_OFF  = 0,
    EC_BPLUS_DEDITHER_CBOD = 1, /* 2x2 checkerboard de-dither (pseudo-transparency & gradients) */
    EC_BPLUS_DEDITHER_BOTH = 2, /* 2x2 checkerboard + vertical-line SGENPT-MIX de-dither */
} EcBplusDeditherMode;

/* Creates a cross-backend SDL_gpu Compute backend (D3D12 / Vulkan / Metal) for Mode B+. */
EcBplusGpu  *ec_bplus_gpu_create(SDL_Renderer *renderer, const char *weights_path, double budget_ms);
void         ec_bplus_gpu_destroy(EcBplusGpu *ctx);
void         ec_bplus_gpu_set_intensity(EcBplusGpu *ctx, float intensity);
void         ec_bplus_gpu_set_dedither(EcBplusGpu *ctx, EcBplusDeditherMode mode);
SDL_Texture *ec_bplus_gpu_process(EcBplusGpu *ctx, const uint32_t *argb,
                                  int width, int height, int stride_px);
int          ec_bplus_gpu_readback(EcBplusGpu *ctx, void *argb, size_t pitch_bytes);
void         ec_bplus_gpu_metrics(const EcBplusGpu *ctx, EcBplusMetrics *out);

#ifdef __cplusplus
}
#endif
#endif /* EC_BPLUS_GPU_H */
