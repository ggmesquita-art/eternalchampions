/*
 * ec_framegen.c — Native GPU Optical Flow Frame Generation (Option B1, SDL_gpu Compute).
 *
 * Host-presentation only: never modifies guest WRAM, VDP state, snapshots, or determinism.
 */

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ec_framegen.h"
#include "fg_gpu_shaders.h"
#include "png_write.h"

#include <SDL3/SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define fg_strcasecmp _stricmp
#else
#include <strings.h>
#define fg_strcasecmp strcasecmp
#endif

#define FG_LEVELS 3u

typedef struct LumaDownUniforms {
    int32_t u_in_w;
    int32_t u_in_h;
    int32_t u_out_w;
    int32_t u_out_h;
    int32_t u_scale;
    int32_t u_mode;
    int32_t _pad0;
    int32_t _pad1;
} LumaDownUniforms;

typedef struct FlowSearchUniforms {
    int32_t u_w;
    int32_t u_h;
    int32_t u_cw;
    int32_t u_ch;
    int32_t u_radius;
    int32_t u_has_coarse;
    float   u_reg;
    float   _pad0;
} FlowSearchUniforms;

typedef struct FlowSmoothUniforms {
    int32_t u_w;
    int32_t u_h;
    int32_t _pad0;
    int32_t _pad1;
} FlowSmoothUniforms;

typedef struct WarpUniforms {
    int32_t u_out_w;
    int32_t u_out_h;
    int32_t u_l0_w;
    int32_t u_l0_h;
    float   u_phase;
    float   u_hud_top;
    float   u_is_arena;
    float   _pad0;
} WarpUniforms;

typedef struct EcFramegenGpu {
    SDL_Renderer  *renderer;
    SDL_GPUDevice *dev;
    const char    *drv_name;
    const char    *fmt_name;

    SDL_GPUComputePipeline *pipe_luma;
    SDL_GPUComputePipeline *pipe_search;
    SDL_GPUComputePipeline *pipe_smooth;
    SDL_GPUComputePipeline *pipe_warp;

    SDL_GPUSampler *smp_linear;
    SDL_GPUTexture *dummy_tex;

    SDL_GPUTexture *frame_tex[2];
    SDL_Texture    *frame_sdl_tex[2];
    SDL_GPUTexture *luma_pyr[2][FG_LEVELS];
    SDL_GPUTexture *flow_fwd[FG_LEVELS];
    SDL_GPUTexture *flow_bwd[FG_LEVELS];
    SDL_GPUTexture *flow_tmp[FG_LEVELS];

    SDL_GPUTexture *gpu_output;
    SDL_Texture    *output;

    SDL_GPUTransferBuffer *upload_tb;
    SDL_GPUTransferBuffer *download_tb;

    unsigned out_w, out_h;
    unsigned src_w, src_h;
    unsigned down_scale;
    unsigned pyr_w[FG_LEVELS];
    unsigned pyr_h[FG_LEVELS];
    int      base_had_gpu;
} EcFramegenGpu;

/* Mode and tick-level state */
static EcFramegenMode s_mode = EC_FRAMEGEN_FLOW;
static int            s_enabled = 0;
static int            s_gpu_failed = 0;

static uint64_t s_tick_id = 0;
static uint64_t s_last_pushed_tick = 0;
static int      s_has_curr = 0;
static int      s_has_prev = 0;
static int      s_flow_valid = 0;
static int      s_curr_idx = 0;

static int      s_cur_is_arena = 0;
static int      s_cut_active = 1;
static double   s_cur_phase = 0.0;

static uint16_t s_prev_state_id = 0xFFFFu;
static int      s_prev_is_arena = 0;
static int      s_prev_display = 0;
static int      s_prev_paused = 1;

/* Telemetry */
static uint64_t s_stat_ticks = 0;
static uint64_t s_stat_presents = 0;
static uint64_t s_stat_generated = 0;
static uint64_t s_stat_cuts = 0;

static EcFramegenGpu *s_ctx = NULL;

void ec_framegen_set_mode(EcFramegenMode mode)
{
    s_mode = (mode == EC_FRAMEGEN_VDP) ? EC_FRAMEGEN_VDP : EC_FRAMEGEN_FLOW;
}

int ec_framegen_set_mode_str_checked(const char *mode)
{
    if (!mode || !*mode)
        return 0;
    if (fg_strcasecmp(mode, "flow") == 0) {
        s_mode = EC_FRAMEGEN_FLOW;
        return 1;
    }
    if (fg_strcasecmp(mode, "vdp") == 0) {
        s_mode = EC_FRAMEGEN_VDP;
        return 1;
    }
    return 0;
}

EcFramegenMode ec_framegen_get_mode(void)
{
    return s_mode;
}

int ec_framegen_want_flow(void)
{
    return (s_enabled && s_mode == EC_FRAMEGEN_FLOW) ? 1 : 0;
}

int ec_framegen_is_gpu_failed(void)
{
    return s_gpu_failed;
}

void ec_framegen_notify_no_gpu(void)
{
    if (!s_gpu_failed) {
        s_gpu_failed = 1;
        fprintf(stderr,
                "[FRAMEGEN] Optical Flow requires SDL_gpu backend (d3d12/vulkan/metal); "
                "falling back to VDP interpolation\n");
    }
}

void ec_framegen_reset(void)
{
    s_has_curr = 0;
    s_has_prev = 0;
    s_flow_valid = 0;
    s_cut_active = 1;
    s_cur_phase = 0.0;
    s_last_pushed_tick = 0;
    s_prev_state_id = 0xFFFFu;
    s_prev_is_arena = 0;
    s_prev_display = 0;
    s_prev_paused = 1;
}

void ec_framegen_configure(int enabled)
{
    int on = enabled ? 1 : 0;
    if (on != s_enabled) {
        s_enabled = on;
        ec_framegen_reset();
    }
}

void ec_framegen_on_tick(uint16_t state_id, int is_arena, int display_on,
                         int paused, int cram_cut)
{
    if (!s_enabled)
        return;

    int cut = (!s_has_curr || paused || !display_on ||
               s_prev_paused || !s_prev_display ||
               is_arena != s_prev_is_arena ||
               state_id != s_prev_state_id ||
               cram_cut) ? 1 : 0;

    ++s_tick_id;
    s_cut_active = cut;
    if (cut)
        ++s_stat_cuts;
    s_cur_is_arena = is_arena ? 1 : 0;
    s_cur_phase = 0.0;

    s_prev_state_id = state_id;
    s_prev_is_arena = is_arena ? 1 : 0;
    s_prev_display = display_on ? 1 : 0;
    s_prev_paused = paused ? 1 : 0;
}

void ec_framegen_set_phase(double phase)
{
    if (phase < 0.0) phase = 0.0;
    if (phase > 1.0) phase = 1.0;
    s_cur_phase = phase;
}

int ec_framegen_needs_base_render(void)
{
    if (!s_enabled || s_mode != EC_FRAMEGEN_FLOW || s_gpu_failed)
        return 1;
    if (!s_has_curr || s_last_pushed_tick != s_tick_id)
        return 1;
    return 0;
}

static SDL_GPUTexture *fg_create_2d_tex(SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt,
                                       SDL_GPUTextureUsageFlags usage,
                                       unsigned w, unsigned h)
{
    SDL_GPUTextureCreateInfo tci;
    SDL_zero(tci);
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = fmt;
    tci.usage = usage;
    tci.width = w;
    tci.height = h;
    tci.layer_count_or_depth = 1u;
    tci.num_levels = 1u;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    return SDL_CreateGPUTexture(dev, &tci);
}

static SDL_Texture *fg_wrap_sdl_tex(SDL_Renderer *renderer, SDL_GPUTexture *gpu_tex,
                                    unsigned w, unsigned h)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    if (!props)
        return NULL;
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, (Sint64)w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, (Sint64)h);
    SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, gpu_tex);
    SDL_Texture *tex = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    }
    return tex;
}

static int fg_select_shader_format(
    SDL_GPUDevice *dev,
    SDL_GPUShaderFormat *out_fmt,
    const char **out_fmt_name,
    const char **out_entry,
    const unsigned char **luma_code, size_t *luma_sz,
    const unsigned char **srch_code, size_t *srch_sz,
    const unsigned char **smth_code, size_t *smth_sz,
    const unsigned char **warp_code, size_t *warp_sz)
{
    SDL_GPUShaderFormat avail = SDL_GetGPUShaderFormats(dev);
    if (avail & SDL_GPU_SHADERFORMAT_SPIRV) {
        *out_fmt = SDL_GPU_SHADERFORMAT_SPIRV;
        *out_fmt_name = "SPIR-V";
        *out_entry = "main";
        *luma_code = fg_luma_down_spv;   *luma_sz = fg_luma_down_spv_size;
        *srch_code = fg_flow_search_spv; *srch_sz = fg_flow_search_spv_size;
        *smth_code = fg_flow_smooth_spv; *smth_sz = fg_flow_smooth_spv_size;
        *warp_code = fg_warp_spv;        *warp_sz = fg_warp_spv_size;
        return (*luma_sz > 1 && *srch_sz > 1 && *smth_sz > 1 && *warp_sz > 1);
    }
    if (avail & SDL_GPU_SHADERFORMAT_DXIL) {
        *out_fmt = SDL_GPU_SHADERFORMAT_DXIL;
        *out_fmt_name = "DXIL";
        *out_entry = "main";
        *luma_code = fg_luma_down_dxil;   *luma_sz = fg_luma_down_dxil_size;
        *srch_code = fg_flow_search_dxil; *srch_sz = fg_flow_search_dxil_size;
        *smth_code = fg_flow_smooth_dxil; *smth_sz = fg_flow_smooth_dxil_size;
        *warp_code = fg_warp_dxil;        *warp_sz = fg_warp_dxil_size;
        return (*luma_sz > 1 && *srch_sz > 1 && *smth_sz > 1 && *warp_sz > 1);
    }
    if (avail & SDL_GPU_SHADERFORMAT_MSL) {
        *out_fmt = SDL_GPU_SHADERFORMAT_MSL;
        *out_fmt_name = "MSL";
        *out_entry = "main0";
        *luma_code = fg_luma_down_msl;   *luma_sz = fg_luma_down_msl_size;
        *srch_code = fg_flow_search_msl; *srch_sz = fg_flow_search_msl_size;
        *smth_code = fg_flow_smooth_msl; *smth_sz = fg_flow_smooth_msl_size;
        *warp_code = fg_warp_msl;        *warp_sz = fg_warp_msl_size;
        return (*luma_sz > 1 && *srch_sz > 1 && *smth_sz > 1 && *warp_sz > 1);
    }
    return 0;
}

static SDL_GPUComputePipeline *fg_create_pipe(
    SDL_GPUDevice *dev, SDL_GPUShaderFormat fmt, const char *entry,
    const unsigned char *code, size_t code_size,
    Uint32 num_samplers, Uint32 num_ro, Uint32 num_rw, Uint32 num_ubo)
{
    SDL_GPUComputePipelineCreateInfo pci;
    SDL_zero(pci);
    pci.code = code;
    pci.code_size = code_size;
    pci.entrypoint = entry;
    pci.format = fmt;
    pci.num_samplers = num_samplers;
    pci.num_readonly_storage_textures = num_ro;
    pci.num_readwrite_storage_textures = num_rw;
    pci.num_uniform_buffers = num_ubo;
    pci.threadcount_x = 8;
    pci.threadcount_y = 8;
    pci.threadcount_z = 1;
    return SDL_CreateGPUComputePipeline(dev, &pci);
}

static int fg_init_dummy(EcFramegenGpu *ctx)
{
    ctx->dummy_tex = fg_create_2d_tex(
        ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, 1u, 1u);
    if (!ctx->dummy_tex)
        return 0;

    SDL_GPUTransferBufferCreateInfo tbci;
    SDL_zero(tbci);
    tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbci.size = 8u; /* 1 RGBA16F pixel = 8 bytes */
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(ctx->dev, &tbci);
    if (!tb)
        return 0;

    void *p = SDL_MapGPUTransferBuffer(ctx->dev, tb, true);
    if (!p) {
        SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
        return 0;
    }
    memset(p, 0, 8u);
    SDL_UnmapGPUTransferBuffer(ctx->dev, tb);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(ctx->dev);
    if (!cmd) {
        SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
        return 0;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo tti;
    SDL_GPUTextureRegion reg;
    SDL_zero(tti);
    SDL_zero(reg);
    tti.transfer_buffer = tb;
    tti.pixels_per_row = 1u;
    tti.rows_per_layer = 1u;
    reg.texture = ctx->dummy_tex;
    reg.w = 1u;
    reg.h = 1u;
    reg.d = 1u;
    SDL_UploadToGPUTexture(copy, &tti, &reg, false);
    SDL_EndGPUCopyPass(copy);
    bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
    return ok ? 1 : 0;
}

static void fg_release_pipelines(EcFramegenGpu *ctx)
{
    if (!ctx || !ctx->dev)
        return;
    if (ctx->smp_linear)  { SDL_ReleaseGPUSampler(ctx->dev, ctx->smp_linear); ctx->smp_linear = NULL; }
    if (ctx->dummy_tex)   { SDL_ReleaseGPUTexture(ctx->dev, ctx->dummy_tex); ctx->dummy_tex = NULL; }
    if (ctx->pipe_luma)   { SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_luma); ctx->pipe_luma = NULL; }
    if (ctx->pipe_search) { SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_search); ctx->pipe_search = NULL; }
    if (ctx->pipe_smooth) { SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_smooth); ctx->pipe_smooth = NULL; }
    if (ctx->pipe_warp)   { SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_warp); ctx->pipe_warp = NULL; }
}

static EcFramegenGpu *fg_create_ctx(SDL_Renderer *renderer)
{
    SDL_GPUDevice *dev = renderer ? SDL_GetGPURendererDevice(renderer) : NULL;
    if (!dev)
        return NULL;

    SDL_GPUShaderFormat fmt = 0;
    const char *fmt_name = NULL, *entry = NULL;
    const unsigned char *luma_c = NULL, *srch_c = NULL, *smth_c = NULL, *warp_c = NULL;
    size_t luma_sz = 0, srch_sz = 0, smth_sz = 0, warp_sz = 0;
    if (!fg_select_shader_format(dev, &fmt, &fmt_name, &entry,
                                 &luma_c, &luma_sz, &srch_c, &srch_sz,
                                 &smth_c, &smth_sz, &warp_c, &warp_sz)) {
        fprintf(stderr, "[FRAMEGEN] no compatible shader format on GPU device\n");
        return NULL;
    }

    if (!SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) {
        fprintf(stderr, "[FRAMEGEN] device lacks R16G16B16A16_FLOAT sampler + compute storage\n");
        return NULL;
    }
    if (!SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE) ||
        !SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ)) {
        fprintf(stderr, "[FRAMEGEN] device lacks R8G8B8A8_UNORM sampler + compute storage\n");
        return NULL;
    }

    EcFramegenGpu *ctx = (EcFramegenGpu *)calloc(1, sizeof(*ctx));
    if (!ctx)
        return NULL;
    ctx->renderer = renderer;
    ctx->dev = dev;
    ctx->drv_name = SDL_GetGPUDeviceDriver(dev);
    ctx->fmt_name = fmt_name;

    ctx->pipe_luma   = fg_create_pipe(dev, fmt, entry, luma_c, luma_sz, 0u, 1u, 1u, 1u);
    ctx->pipe_search = fg_create_pipe(dev, fmt, entry, srch_c, srch_sz, 0u, 3u, 1u, 1u);
    ctx->pipe_smooth = fg_create_pipe(dev, fmt, entry, smth_c, smth_sz, 0u, 2u, 1u, 1u);
    ctx->pipe_warp   = fg_create_pipe(dev, fmt, entry, warp_c, warp_sz, 4u, 0u, 1u, 1u);

    SDL_GPUSamplerCreateInfo sci;
    SDL_zero(sci);
    sci.min_filter = SDL_GPU_FILTER_LINEAR;
    sci.mag_filter = SDL_GPU_FILTER_LINEAR;
    sci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sci.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    ctx->smp_linear = SDL_CreateGPUSampler(dev, &sci);

    if (!ctx->pipe_luma || !ctx->pipe_search || !ctx->pipe_smooth || !ctx->pipe_warp || !ctx->smp_linear) {
        fprintf(stderr, "[FRAMEGEN] SDL_CreateGPUComputePipeline failed: %s\n", SDL_GetError());
        fg_release_pipelines(ctx);
        free(ctx);
        return NULL;
    }

    if (!fg_init_dummy(ctx)) {
        fprintf(stderr, "[FRAMEGEN] dummy texture init failed: %s\n", SDL_GetError());
        fg_release_pipelines(ctx);
        free(ctx);
        return NULL;
    }

    const char *dev_name = SDL_GetStringProperty(
        SDL_GetGPUDeviceProperties(dev), SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown");
    fprintf(stderr, "[FRAMEGEN] Optical Flow GPU enabled: driver=%s device=\"%s\" fmt=%s\n",
            ctx->drv_name ? ctx->drv_name : "unknown",
            dev_name ? dev_name : "unknown",
            ctx->fmt_name ? ctx->fmt_name : "unknown");
    return ctx;
}

static void fg_release_sized(EcFramegenGpu *ctx)
{
    if (!ctx || !ctx->dev)
        return;

    if (ctx->output) { SDL_DestroyTexture(ctx->output); ctx->output = NULL; }
    if (ctx->gpu_output) { SDL_ReleaseGPUTexture(ctx->dev, ctx->gpu_output); ctx->gpu_output = NULL; }

    for (unsigned s = 0; s < 2u; ++s) {
        if (ctx->frame_sdl_tex[s]) { SDL_DestroyTexture(ctx->frame_sdl_tex[s]); ctx->frame_sdl_tex[s] = NULL; }
        if (ctx->frame_tex[s]) { SDL_ReleaseGPUTexture(ctx->dev, ctx->frame_tex[s]); ctx->frame_tex[s] = NULL; }
        for (unsigned k = 0; k < FG_LEVELS; ++k) {
            if (ctx->luma_pyr[s][k]) {
                SDL_ReleaseGPUTexture(ctx->dev, ctx->luma_pyr[s][k]);
                ctx->luma_pyr[s][k] = NULL;
            }
        }
    }
    for (unsigned k = 0; k < FG_LEVELS; ++k) {
        if (ctx->flow_fwd[k]) { SDL_ReleaseGPUTexture(ctx->dev, ctx->flow_fwd[k]); ctx->flow_fwd[k] = NULL; }
        if (ctx->flow_bwd[k]) { SDL_ReleaseGPUTexture(ctx->dev, ctx->flow_bwd[k]); ctx->flow_bwd[k] = NULL; }
        if (ctx->flow_tmp[k]) { SDL_ReleaseGPUTexture(ctx->dev, ctx->flow_tmp[k]); ctx->flow_tmp[k] = NULL; }
    }
    if (ctx->upload_tb) { SDL_ReleaseGPUTransferBuffer(ctx->dev, ctx->upload_tb); ctx->upload_tb = NULL; }
    if (ctx->download_tb) { SDL_ReleaseGPUTransferBuffer(ctx->dev, ctx->download_tb); ctx->download_tb = NULL; }
    ctx->out_w = ctx->out_h = 0u;
    ctx->src_w = ctx->src_h = 0u;
}

static int fg_ensure_size(EcFramegenGpu *ctx, unsigned out_w, unsigned out_h,
                          unsigned src_w, unsigned src_h)
{
    if (ctx->output && ctx->out_w == out_w && ctx->out_h == out_h &&
        ctx->src_w == src_w && ctx->src_h == src_h)
        return 1;
    if (out_w < 16u || out_h < 16u)
        return 0;

    fg_release_sized(ctx);

    unsigned ds = 1u;
    while ((out_w / ds) > 256u && ds < 16u)
        ds *= 2u;
    unsigned lw = out_w / ds;
    unsigned lh = out_h / ds;
    if (lw < 16u) lw = 16u;
    if (lh < 16u) lh = 16u;
    ctx->down_scale = ds;

    for (unsigned k = 0; k < FG_LEVELS; ++k) {
        ctx->pyr_w[k] = lw;
        ctx->pyr_h[k] = lh;
        lw = (lw / 2u >= 8u) ? (lw / 2u) : 8u;
        lh = (lh / 2u >= 8u) ? (lh / 2u) : 8u;
    }

    SDL_GPUTextureUsageFlags rw_usage =
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    SDL_GPUTextureUsageFlags flow_usage = rw_usage | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTextureUsageFlags frame_usage =
        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;

    for (unsigned s = 0; s < 2u; ++s) {
        ctx->frame_tex[s] = fg_create_2d_tex(
            ctx->dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, frame_usage, out_w, out_h);
        if (!ctx->frame_tex[s]) goto fail;
        ctx->frame_sdl_tex[s] = fg_wrap_sdl_tex(ctx->renderer, ctx->frame_tex[s], out_w, out_h);
        if (!ctx->frame_sdl_tex[s]) goto fail;
        for (unsigned k = 0; k < FG_LEVELS; ++k) {
            ctx->luma_pyr[s][k] = fg_create_2d_tex(
                ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                rw_usage, ctx->pyr_w[k], ctx->pyr_h[k]);
            if (!ctx->luma_pyr[s][k]) goto fail;
        }
    }
    for (unsigned k = 0; k < FG_LEVELS; ++k) {
        ctx->flow_fwd[k] = fg_create_2d_tex(
            ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            flow_usage, ctx->pyr_w[k], ctx->pyr_h[k]);
        ctx->flow_bwd[k] = fg_create_2d_tex(
            ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            flow_usage, ctx->pyr_w[k], ctx->pyr_h[k]);
        ctx->flow_tmp[k] = fg_create_2d_tex(
            ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            rw_usage, ctx->pyr_w[k], ctx->pyr_h[k]);
        if (!ctx->flow_fwd[k] || !ctx->flow_bwd[k] || !ctx->flow_tmp[k])
            goto fail;
    }

    ctx->gpu_output = fg_create_2d_tex(
        ctx->dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        out_w, out_h);
    if (!ctx->gpu_output) goto fail;
    ctx->output = fg_wrap_sdl_tex(ctx->renderer, ctx->gpu_output, out_w, out_h);
    if (!ctx->output) goto fail;

    SDL_GPUTransferBufferCreateInfo utb;
    SDL_zero(utb);
    utb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    utb.size = (Uint32)(out_w * out_h * 4u);
    ctx->upload_tb = SDL_CreateGPUTransferBuffer(ctx->dev, &utb);
    if (!ctx->upload_tb) goto fail;

    ctx->out_w = out_w;
    ctx->out_h = out_h;
    ctx->src_w = src_w;
    ctx->src_h = src_h;
    ec_framegen_reset();
    return 1;

fail:
    fprintf(stderr, "[FRAMEGEN] texture/resource allocation failed for %ux%u: %s\n",
            out_w, out_h, SDL_GetError());
    fg_release_sized(ctx);
    return 0;
}

static void fg_dispatch_luma_pyramid(EcFramegenGpu *ctx, SDL_GPUCommandBuffer *cmd, int slot)
{
    for (unsigned k = 0; k < FG_LEVELS; ++k) {
        SDL_GPUStorageTextureReadWriteBinding rw;
        SDL_zero(rw);
        rw.texture = ctx->luma_pyr[slot][k];
        rw.cycle = true;

        SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
        SDL_BindGPUComputePipeline(pass, ctx->pipe_luma);
        SDL_GPUTexture *in_tex = (k == 0u) ? ctx->frame_tex[slot] : ctx->luma_pyr[slot][k - 1u];
        SDL_BindGPUComputeStorageTextures(pass, 0, &in_tex, 1);

        LumaDownUniforms u;
        memset(&u, 0, sizeof(u));
        u.u_in_w  = (int32_t)((k == 0u) ? ctx->out_w : ctx->pyr_w[k - 1u]);
        u.u_in_h  = (int32_t)((k == 0u) ? ctx->out_h : ctx->pyr_h[k - 1u]);
        u.u_out_w = (int32_t)ctx->pyr_w[k];
        u.u_out_h = (int32_t)ctx->pyr_h[k];
        u.u_scale = (int32_t)((k == 0u) ? ctx->down_scale : 2u);
        u.u_mode  = (k == 0u) ? 0 : 1;
        SDL_PushGPUComputeUniformData(cmd, 0, &u, (Uint32)sizeof(u));
        SDL_DispatchGPUCompute(pass,
            (Uint32)((ctx->pyr_w[k] + 7u) / 8u),
            (Uint32)((ctx->pyr_h[k] + 7u) / 8u), 1u);
        SDL_EndGPUComputePass(pass);
    }
}

static void fg_dispatch_flow_direction(
    EcFramegenGpu *ctx, SDL_GPUCommandBuffer *cmd,
    int src_slot, int dst_slot, SDL_GPUTexture **out_flow)
{
    for (int k = (int)FG_LEVELS - 1; k >= 0; --k) {
        unsigned uk = (unsigned)k;
        unsigned w = ctx->pyr_w[uk];
        unsigned h = ctx->pyr_h[uk];
        int has_coarse = (uk + 1u < FG_LEVELS) ? 1 : 0;

        /* Coarse-to-fine block search into flow_tmp[uk] */
        {
            SDL_GPUStorageTextureReadWriteBinding rw;
            SDL_zero(rw);
            rw.texture = ctx->flow_tmp[uk];
            rw.cycle = true;

            SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
            SDL_BindGPUComputePipeline(pass, ctx->pipe_search);
            SDL_GPUTexture *ro[3] = {
                ctx->luma_pyr[src_slot][uk],
                ctx->luma_pyr[dst_slot][uk],
                has_coarse ? out_flow[uk + 1u] : ctx->dummy_tex
            };
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);

            FlowSearchUniforms u;
            memset(&u, 0, sizeof(u));
            u.u_w = (int32_t)w;
            u.u_h = (int32_t)h;
            u.u_cw = (int32_t)(has_coarse ? ctx->pyr_w[uk + 1u] : 1u);
            u.u_ch = (int32_t)(has_coarse ? ctx->pyr_h[uk + 1u] : 1u);
            u.u_radius = (uk == 0u) ? 1 : ((uk == FG_LEVELS - 1u) ? 3 : 2);
            u.u_has_coarse = has_coarse;
            u.u_reg = 0.002f;
            SDL_PushGPUComputeUniformData(cmd, 0, &u, (Uint32)sizeof(u));
            SDL_DispatchGPUCompute(pass, (Uint32)((w + 7u) / 8u), (Uint32)((h + 7u) / 8u), 1u);
            SDL_EndGPUComputePass(pass);
        }

        /* Edge-preserving joint-bilateral smooth into out_flow[uk] */
        {
            SDL_GPUStorageTextureReadWriteBinding rw;
            SDL_zero(rw);
            rw.texture = out_flow[uk];
            rw.cycle = true;

            SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
            SDL_BindGPUComputePipeline(pass, ctx->pipe_smooth);
            SDL_GPUTexture *ro[2] = {
                ctx->flow_tmp[uk],
                ctx->luma_pyr[src_slot][uk]
            };
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);

            FlowSmoothUniforms u;
            memset(&u, 0, sizeof(u));
            u.u_w = (int32_t)w;
            u.u_h = (int32_t)h;
            SDL_PushGPUComputeUniformData(cmd, 0, &u, (Uint32)sizeof(u));
            SDL_DispatchGPUCompute(pass, (Uint32)((w + 7u) / 8u), (Uint32)((h + 7u) / 8u), 1u);
            SDL_EndGPUComputePass(pass);
        }
    }
}

static void fg_dispatch_warp(EcFramegenGpu *ctx, SDL_GPUCommandBuffer *cmd,
                             int prev_slot, int curr_slot, double phase)
{
    SDL_GPUStorageTextureReadWriteBinding rw;
    SDL_zero(rw);
    rw.texture = ctx->gpu_output;
    rw.cycle = true;

    SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
    SDL_BindGPUComputePipeline(pass, ctx->pipe_warp);
    SDL_GPUTextureSamplerBinding bindings[4];
    bindings[0].texture = ctx->frame_tex[prev_slot];
    bindings[0].sampler = ctx->smp_linear;
    bindings[1].texture = ctx->frame_tex[curr_slot];
    bindings[1].sampler = ctx->smp_linear;
    bindings[2].texture = ctx->flow_fwd[0];
    bindings[2].sampler = ctx->smp_linear;
    bindings[3].texture = ctx->flow_bwd[0];
    bindings[3].sampler = ctx->smp_linear;
    SDL_BindGPUComputeSamplers(pass, 0, bindings, 4);

    WarpUniforms u;
    memset(&u, 0, sizeof(u));
    u.u_out_w = (int32_t)ctx->out_w;
    u.u_out_h = (int32_t)ctx->out_h;
    u.u_l0_w = (int32_t)ctx->pyr_w[0];
    u.u_l0_h = (int32_t)ctx->pyr_h[0];
    u.u_phase = (float)phase;
    u.u_hud_top = 36.0f / 224.0f;
    u.u_is_arena = s_cur_is_arena ? 1.0f : 0.0f;
    SDL_PushGPUComputeUniformData(cmd, 0, &u, (Uint32)sizeof(u));
    SDL_DispatchGPUCompute(pass,
        (Uint32)((ctx->out_w + 7u) / 8u),
        (Uint32)((ctx->out_h + 7u) / 8u), 1u);
    SDL_EndGPUComputePass(pass);
}

static int fg_readback_output_argb(EcFramegenGpu *ctx, uint32_t *argb)
{
    Uint32 byte_sz = (Uint32)(ctx->out_w * ctx->out_h * 4u);
    if (!ctx->download_tb) {
        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        tbci.size = byte_sz;
        ctx->download_tb = SDL_CreateGPUTransferBuffer(ctx->dev, &tbci);
        if (!ctx->download_tb)
            return 0;
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(ctx->dev);
    if (!cmd)
        return 0;

    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_zero(src);
    SDL_zero(dst);
    src.texture = ctx->gpu_output;
    src.w = ctx->out_w;
    src.h = ctx->out_h;
    src.d = 1u;
    dst.transfer_buffer = ctx->download_tb;
    dst.pixels_per_row = ctx->out_w;
    dst.rows_per_layer = ctx->out_h;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence)
        return 0;
    bool waited = SDL_WaitForGPUFences(ctx->dev, true, &fence, 1);
    SDL_ReleaseGPUFence(ctx->dev, fence);
    if (!waited)
        return 0;

    const uint8_t *rgba = (const uint8_t *)SDL_MapGPUTransferBuffer(ctx->dev, ctx->download_tb, false);
    if (!rgba)
        return 0;

    for (unsigned y = 0; y < ctx->out_h; ++y) {
        const uint8_t *src_row = rgba + (size_t)y * ctx->out_w * 4u;
        uint32_t *dst_row = argb + (size_t)y * ctx->out_w;
        for (unsigned x = 0; x < ctx->out_w; ++x) {
            const uint8_t *px = src_row + (size_t)x * 4u;
            dst_row[x] = ((uint32_t)px[3] << 24) | ((uint32_t)px[0] << 16) |
                         ((uint32_t)px[1] << 8) | (uint32_t)px[2];
        }
    }

    SDL_UnmapGPUTransferBuffer(ctx->dev, ctx->download_tb);
    return 1;
}

static void fg_maybe_capture(EcFramegenGpu *ctx)
{
    const char *cap_out = getenv("EC_FRAMEGEN_CAPTURE");
    if (!cap_out || !*cap_out)
        return;

    uint64_t target = 1u;
    const char *at = getenv("EC_FRAMEGEN_CAPTURE_AT");
    if (at && *at) {
        char *end = NULL;
        unsigned long long v = strtoull(at, &end, 10);
        if (!end || *end)
            return;
        target = (uint64_t)v;
    }
    if (s_stat_generated != target)
        return;

    uint32_t *argb = (uint32_t *)malloc((size_t)ctx->out_w * ctx->out_h * sizeof(uint32_t));
    if (!argb)
        return;
    if (fg_readback_output_argb(ctx, argb)) {
        if (png_write_argb(cap_out, argb, (int)ctx->out_w, (int)ctx->out_h, (int)ctx->out_w) == 0) {
            fprintf(stderr, "[FRAMEGEN_CAPTURE] gen=%llu phase=%.3f wrote %s (%ux%u)\n",
                    (unsigned long long)s_stat_generated, s_cur_phase,
                    cap_out, ctx->out_w, ctx->out_h);
        }
    }
    free(argb);
}

static int fg_push_curr_frame(EcFramegenGpu *ctx, SDL_GPUCommandBuffer *cmd,
                              SDL_GPUTexture *src_gpu, const uint32_t *argb,
                              unsigned w, unsigned h, int stride_px)
{
    int slot = s_curr_idx;
    if (src_gpu) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureLocation src_loc, dst_loc;
        SDL_zero(src_loc);
        SDL_zero(dst_loc);
        src_loc.texture = src_gpu;
        dst_loc.texture = ctx->frame_tex[slot];
        SDL_CopyGPUTextureToTexture(copy, &src_loc, &dst_loc, w, h, 1u, true);
        SDL_EndGPUCopyPass(copy);
        return 1;
    }

    if (!argb)
        return 0;
    uint32_t *dst_px = (uint32_t *)SDL_MapGPUTransferBuffer(ctx->dev, ctx->upload_tb, true);
    if (!dst_px)
        return 0;
    for (unsigned y = 0; y < h; ++y) {
        const uint32_t *srow = argb + (size_t)y * (size_t)stride_px;
        uint32_t *drow = dst_px + (size_t)y * w;
        for (unsigned x = 0; x < w; ++x) {
            uint32_t p = srow[x];
            /* Swizzle ARGB8888 (BGRA bytes) -> R8G8B8A8_UNORM (RGBA bytes) */
            drow[x] = (p & 0xFF00FF00u) |
                      ((p & 0x00FF0000u) >> 16) |
                      ((p & 0x000000FFu) << 16);
        }
    }
    SDL_UnmapGPUTransferBuffer(ctx->dev, ctx->upload_tb);

    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo tti;
    SDL_GPUTextureRegion reg;
    SDL_zero(tti);
    SDL_zero(reg);
    tti.transfer_buffer = ctx->upload_tb;
    tti.pixels_per_row = w;
    tti.rows_per_layer = h;
    reg.texture = ctx->frame_tex[slot];
    reg.w = w;
    reg.h = h;
    reg.d = 1u;
    SDL_UploadToGPUTexture(copy, &tti, &reg, true);
    SDL_EndGPUCopyPass(copy);
    return 1;
}

SDL_Texture *ec_framegen_process(SDL_Renderer *renderer, SDL_Texture *base_tex,
                                 const uint32_t *argb,
                                 int width, int height, int stride_px)
{
    if (!ec_framegen_want_flow() || s_gpu_failed || !renderer ||
        width <= 0 || height <= 0 || stride_px < width)
        return base_tex;

    if (!s_ctx) {
        s_ctx = fg_create_ctx(renderer);
        if (!s_ctx) {
            s_gpu_failed = 1;
            return base_tex;
        }
    }
    EcFramegenGpu *ctx = s_ctx;

    int need_push = (!s_has_curr || s_last_pushed_tick != s_tick_id);
    if (!need_push && (ctx->src_w != (unsigned)width || ctx->src_h != (unsigned)height)) {
        ec_framegen_reset();
        need_push = 1;
    }

    SDL_GPUTexture *src_gpu = NULL;
    unsigned target_w = (unsigned)width;
    unsigned target_h = (unsigned)height;
    if (need_push) {
        if (base_tex) {
            float fw = 0.0f, fh = 0.0f;
            if (SDL_GetTextureSize(base_tex, &fw, &fh) && fw > 0.0f && fh > 0.0f) {
                src_gpu = (SDL_GPUTexture *)SDL_GetPointerProperty(
                    SDL_GetTextureProperties(base_tex),
                    SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL);
                if (src_gpu) {
                    target_w = (unsigned)fw;
                    target_h = (unsigned)fh;
                }
            }
        }
        if (!fg_ensure_size(ctx, target_w, target_h, (unsigned)width, (unsigned)height)) {
            s_gpu_failed = 1;
            return base_tex;
        }
    }

    if (!SDL_FlushRenderer(renderer)) {
        s_gpu_failed = 1;
        return base_tex;
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(ctx->dev);
    if (!cmd) {
        s_gpu_failed = 1;
        return base_tex;
    }

    int computed_flow = 0;
    if (need_push) {
        int next_slot = s_has_curr ? (s_curr_idx ^ 1) : 0;
        int prev_slot = s_curr_idx;
        int had_prev_slot = s_has_curr;
        s_curr_idx = next_slot;

        if (!fg_push_curr_frame(ctx, cmd, src_gpu, argb, ctx->out_w, ctx->out_h, stride_px)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return base_tex;
        }
        fg_dispatch_luma_pyramid(ctx, cmd, s_curr_idx);

        s_has_curr = 1;
        s_has_prev = had_prev_slot;
        s_last_pushed_tick = s_tick_id;
        ctx->base_had_gpu = (src_gpu != NULL);
        ++s_stat_ticks;

        if (s_has_prev && !s_cut_active) {
            fg_dispatch_flow_direction(ctx, cmd, prev_slot, s_curr_idx, ctx->flow_fwd);
            fg_dispatch_flow_direction(ctx, cmd, s_curr_idx, prev_slot, ctx->flow_bwd);
            s_flow_valid = 1;
            computed_flow = 1;
        } else {
            s_flow_valid = 0;
        }
    }

    int want_warp = (s_has_prev && s_flow_valid && !s_cut_active &&
                     s_cur_phase > 0.001 && s_cur_phase < 0.999);
    if (want_warp) {
        int prev_slot = s_curr_idx ^ 1;
        fg_dispatch_warp(ctx, cmd, prev_slot, s_curr_idx, s_cur_phase);
    } else if (!need_push && !computed_flow) {
        /* Nothing queued on GPU for exact cached keyframe repeat */
        SDL_CancelGPUCommandBuffer(cmd);
        ++s_stat_presents;
        return ctx->frame_sdl_tex[s_curr_idx];
    }

    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        fprintf(stderr, "[FRAMEGEN] command buffer submit failed: %s; falling back\n", SDL_GetError());
        s_gpu_failed = 1;
        return base_tex;
    }

    ++s_stat_presents;
    if (want_warp) {
        ++s_stat_generated;
        fg_maybe_capture(ctx);
        return ctx->output;
    }
    return ctx->frame_sdl_tex[s_curr_idx];
}

void ec_framegen_destroy(void)
{
    if (s_ctx) {
        EcFramegenGpu *ctx = s_ctx;
        if (s_stat_presents > 0 || s_stat_ticks > 0) {
            fprintf(stderr,
                    "[FRAMEGEN] driver=%s fmt=%s | ticks=%llu presents=%llu generated=%llu cuts=%llu | out=%ux%u L0=%ux%u\n",
                    ctx->drv_name ? ctx->drv_name : "unknown",
                    ctx->fmt_name ? ctx->fmt_name : "unknown",
                    (unsigned long long)s_stat_ticks,
                    (unsigned long long)s_stat_presents,
                    (unsigned long long)s_stat_generated,
                    (unsigned long long)s_stat_cuts,
                    ctx->out_w, ctx->out_h,
                    ctx->pyr_w[0], ctx->pyr_h[0]);
        }
        fg_release_sized(ctx);
        fg_release_pipelines(ctx);
        free(ctx);
        s_ctx = NULL;
    }
    ec_framegen_reset();
    s_gpu_failed = 0;
    s_tick_id = 0;
    s_stat_ticks = 0;
    s_stat_presents = 0;
    s_stat_generated = 0;
    s_stat_cuts = 0;
}
