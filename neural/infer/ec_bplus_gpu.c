/*
 * ec_bplus_gpu.c — SDL_gpu Compute backend for Mode B+ (ECStudentESPCN4x),
 * supporting Direct3D 12 (DXIL), Vulkan (SPIR-V), and Metal (MSL) cleanly
 * through SDL3's SDL_GPUDevice attached to SDL_CreateGPURenderer.
 *
 * Host-presentation only: never alters guest WRAM, VDP state, snapshots or determinism.
 */

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ec_bplus_gpu.h"
#include "bplus_gpu_shaders.h"
#include "png_write.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ECBP_MAGIC_0 'E'
#define ECBP_MAGIC_1 'C'
#define ECBP_MAGIC_2 'B'
#define ECBP_MAGIC_3 'P'
#define ECBP_VERSION 1u
#define ECBP_MAX_BLOCKS 16u
#define ECBP_MAX_LAYERS (2u + 2u * ECBP_MAX_BLOCKS)
#define BPLUS_MAX_SAMPLES 4096u
#define BPLUS_GOK 2u
#define BPLUS_TW  32u
#define BPLUS_TH  8u

typedef struct LayerDesc {
    unsigned w_offset; /* index in mat4 array */
    unsigned b_offset; /* index in vec4 array */
    unsigned g_in;
    unsigned g_out;
} LayerDesc;

typedef struct EcbpModel {
    unsigned  channels;
    unsigned  num_blocks;
    unsigned  scale;
    float     slope;
    unsigned  layer_count;
    LayerDesc layers[ECBP_MAX_LAYERS];
    float    *weights_mat4; /* total_mat4 * 16 floats */
    size_t    total_mat4;
    float    *biases_vec4;  /* total_vec4 * 4 floats */
    size_t    total_vec4;
} EcbpModel;

typedef struct DeditherUniforms {
    int32_t u_width;
    int32_t u_height;
    int32_t u_mode;
    int32_t _pad0;
} DeditherUniforms;

typedef struct ConvUniforms {
    int32_t u_width;
    int32_t u_height;
    int32_t u_g_in;
    int32_t u_g_out;
    int32_t u_w_offset;
    int32_t u_b_offset;
    int32_t u_act;
    int32_t u_add_res;
    float   u_slope;
    float   _pad0;
    float   _pad1;
    float   _pad2;
} ConvUniforms;

typedef struct UpscaleUniforms {
    int32_t u_in_w;
    int32_t u_in_h;
    int32_t u_scale;
    float   u_intensity;
} UpscaleUniforms;

struct EcBplusGpu {
    SDL_Renderer  *renderer;
    SDL_GPUDevice *dev;
    SDL_Texture   *output;      /* wraps gpu_output zero-copy via external GPU texture prop */
    SDL_GPUTexture *gpu_output; /* 2D R8G8B8A8_UNORM (SAMPLER | COMPUTE_STORAGE_WRITE) */

    EcbpModel model;

    SDL_GPUComputePipeline *pipe_dedither;
    SDL_GPUComputePipeline *pipe_conv;
    SDL_GPUComputePipeline *pipe_upscale;

    SDL_GPUBuffer *buf_w;
    SDL_GPUBuffer *buf_b;

    SDL_GPUTexture *tex_in;
    SDL_GPUTexture *tex_dedither;
    SDL_GPUTexture *tex_feat[3];
    SDL_GPUTexture *tex_tail;

    SDL_GPUTransferBuffer *upload_tb;
    SDL_GPUTransferBuffer *download_tb;

    float               intensity;
    EcBplusDeditherMode dedither_mode;
    int                 sync_timing;

    double  *samples_ms;
    unsigned sample_count;
    double   budget_ms;

    unsigned in_w, in_h, out_w, out_h;
    int      failed;

    EcBplusMetrics metrics;
};

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float read_le_f32(const uint8_t *p)
{
    uint32_t u = read_le32(p);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static void free_ecbp_model(EcbpModel *m)
{
    free(m->weights_mat4);
    free(m->biases_vec4);
    memset(m, 0, sizeof(*m));
}

static int pack_conv_layer(
    EcbpModel *m, unsigned layer_idx,
    const uint8_t *payload, size_t *float_cursor, size_t total_floats,
    unsigned out_ch, unsigned in_ch,
    size_t mat4_cursor, size_t vec4_cursor)
{
    size_t w_floats = (size_t)out_ch * in_ch * 9u;
    size_t b_floats = (size_t)out_ch;
    if (*float_cursor + w_floats + b_floats > total_floats)
        return 0;

    unsigned g_out = out_ch / 4u;
    unsigned g_in = in_ch / 4u;
    const uint8_t *w_raw = payload + (*float_cursor) * 4u;
    const uint8_t *b_raw = payload + (*float_cursor + w_floats) * 4u;

    for (unsigned go = 0; go < g_out; ++go) {
        for (unsigned gi = 0; gi < g_in; ++gi) {
            for (unsigned dy = 0; dy < 3u; ++dy) {
                for (unsigned dx = 0; dx < 3u; ++dx) {
                    size_t mat_idx = mat4_cursor + ((size_t)(go * g_in + gi) * 9u + dy * 3u + dx);
                    float *dst = m->weights_mat4 + mat_idx * 16u;
                    for (unsigned ic_l = 0; ic_l < 4u; ++ic_l) {
                        unsigned ic = gi * 4u + ic_l;
                        for (unsigned oc_l = 0; oc_l < 4u; ++oc_l) {
                            unsigned oc = go * 4u + oc_l;
                            size_t src_idx = (((size_t)oc * in_ch + ic) * 3u + dy) * 3u + dx;
                            /* Column-packed: 4 float4 columns per 4x4 weight matrix (col = ic_l, row = oc_l). */
                            dst[ic_l * 4u + oc_l] = read_le_f32(w_raw + src_idx * 4u);
                        }
                    }
                }
            }
        }
        float *bdst = m->biases_vec4 + (vec4_cursor + go) * 4u;
        for (unsigned oc_l = 0; oc_l < 4u; ++oc_l) {
            bdst[oc_l] = read_le_f32(b_raw + ((size_t)go * 4u + oc_l) * 4u);
        }
    }

    m->layers[layer_idx].w_offset = (unsigned)mat4_cursor;
    m->layers[layer_idx].b_offset = (unsigned)vec4_cursor;
    m->layers[layer_idx].g_in = g_in;
    m->layers[layer_idx].g_out = g_out;

    *float_cursor += w_floats + b_floats;
    return 1;
}

static int load_ecbp_model(const char *path, EcbpModel *out)
{
    memset(out, 0, sizeof(*out));
    if (!path || !*path) {
        fprintf(stderr, "[BPLUS_GPU] empty model path\n");
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[BPLUS_GPU] failed to open %s\n", path);
        return 0;
    }
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return 0; }
    long fsz = ftell(fp);
    if (fsz < 32 || fsz > 64L * 1024L * 1024L || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        fprintf(stderr, "[BPLUS_GPU] invalid file size for %s\n", path);
        return 0;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf) { fclose(fp); return 0; }
    size_t nr = fread(buf, 1, (size_t)fsz, fp);
    fclose(fp);
    if (nr != (size_t)fsz) { free(buf); return 0; }

    if (buf[0] != ECBP_MAGIC_0 || buf[1] != ECBP_MAGIC_1 ||
        buf[2] != ECBP_MAGIC_2 || buf[3] != ECBP_MAGIC_3) {
        free(buf);
        fprintf(stderr, "[BPLUS_GPU] invalid ECBP magic in %s\n", path);
        return 0;
    }

    uint32_t ver = read_le32(buf + 4);
    uint32_t ch = read_le32(buf + 8);
    uint32_t nb = read_le32(buf + 12);
    uint32_t sc = read_le32(buf + 16);
    float slope = read_le_f32(buf + 20);
    uint32_t total_floats = read_le32(buf + 24);
    uint32_t expected_crc = read_le32(buf + 28);

    unsigned out_tail_ch = 4u * sc * sc;
    size_t expected_floats = (size_t)(ch * 4u * 9u + ch) +
        (size_t)nb * 2u * ((size_t)ch * ch * 9u + ch) +
        (size_t)(out_tail_ch * ch * 9u + out_tail_ch);

    if (ver != ECBP_VERSION || ch == 0 || (ch % 4u) != 0 ||
        nb < 1u || nb > ECBP_MAX_BLOCKS || sc < 1u || sc > 4u ||
        (size_t)total_floats != expected_floats ||
        (size_t)fsz != 32u + (size_t)total_floats * 4u) {
        free(buf);
        fprintf(stderr, "[BPLUS_GPU] invalid ECBP header metadata in %s\n", path);
        return 0;
    }

    const uint8_t *payload = buf + 32;
    uint32_t actual_crc = png_crc32(payload, (size_t)total_floats * 4u);
    if (actual_crc != expected_crc) {
        free(buf);
        fprintf(stderr, "[BPLUS_GPU] ECBP CRC32 mismatch (%08x != %08x)\n", actual_crc, expected_crc);
        return 0;
    }

    unsigned g_c = ch / 4u;
    unsigned g_tail = out_tail_ch / 4u;
    size_t total_mat4 = (size_t)g_c * 1u * 9u +
        (size_t)nb * 2u * ((size_t)g_c * g_c * 9u) +
        (size_t)g_tail * g_c * 9u;
    size_t total_vec4 = (size_t)g_c + (size_t)nb * 2u * g_c + g_tail;

    out->weights_mat4 = (float *)calloc(total_mat4 * 16u, sizeof(float));
    out->biases_vec4 = (float *)calloc(total_vec4 * 4u, sizeof(float));
    if (!out->weights_mat4 || !out->biases_vec4) {
        free(buf);
        free_ecbp_model(out);
        return 0;
    }
    out->channels = ch;
    out->num_blocks = nb;
    out->scale = sc;
    out->slope = slope;
    out->layer_count = 2u + 2u * nb;
    out->total_mat4 = total_mat4;
    out->total_vec4 = total_vec4;

    size_t fcur = 0, mcur = 0, vcur = 0;
    if (!pack_conv_layer(out, 0, payload, &fcur, total_floats, ch, 4u, mcur, vcur)) {
        free(buf); free_ecbp_model(out); return 0;
    }
    mcur += (size_t)g_c * 1u * 9u;
    vcur += g_c;

    for (unsigned b = 0; b < nb; ++b) {
        if (!pack_conv_layer(out, 1u + b * 2u, payload, &fcur, total_floats, ch, ch, mcur, vcur)) {
            free(buf); free_ecbp_model(out); return 0;
        }
        mcur += (size_t)g_c * g_c * 9u;
        vcur += g_c;
        if (!pack_conv_layer(out, 1u + b * 2u + 1u, payload, &fcur, total_floats, ch, ch, mcur, vcur)) {
            free(buf); free_ecbp_model(out); return 0;
        }
        mcur += (size_t)g_c * g_c * 9u;
        vcur += g_c;
    }

    if (!pack_conv_layer(out, 1u + 2u * nb, payload, &fcur, total_floats, out_tail_ch, ch, mcur, vcur)) {
        free(buf); free_ecbp_model(out); return 0;
    }

    free(buf);
    return 1;
}

static void record_sample_ms(EcBplusGpu *ctx, double ms)
{
    ctx->metrics.last_gpu_ms = ms;
    ctx->metrics.timed_samples++;
    if (ctx->samples_ms && ctx->sample_count < BPLUS_MAX_SAMPLES)
        ctx->samples_ms[ctx->sample_count++] = ms;
}

static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

static void finalize_stats(EcBplusGpu *ctx, EcBplusMetrics *out)
{
    if (!ctx->samples_ms || ctx->sample_count == 0) {
        out->p50_gpu_ms = 0.0;
        out->p99_gpu_ms = 0.0;
        out->mean_gpu_ms = 0.0;
        return;
    }
    double *sorted = (double *)malloc(sizeof(double) * ctx->sample_count);
    if (!sorted) return;
    memcpy(sorted, ctx->samples_ms, sizeof(double) * ctx->sample_count);
    qsort(sorted, ctx->sample_count, sizeof(double), cmp_double);

    unsigned n = ctx->sample_count;
    out->p50_gpu_ms = (n & 1u) ? sorted[n / 2u] : 0.5 * (sorted[n / 2u - 1u] + sorted[n / 2u]);
    unsigned p99_idx = (unsigned)(0.99 * (double)(n - 1u));
    if (p99_idx >= n) p99_idx = n - 1u;
    out->p99_gpu_ms = sorted[p99_idx];
    double sum = 0.0;
    for (unsigned i = 0; i < n; ++i) sum += sorted[i];
    out->mean_gpu_ms = sum / (double)n;
    free(sorted);
}

static int select_shader_format(
    SDL_GPUDevice *dev,
    SDL_GPUShaderFormat *out_fmt,
    const char **out_fmt_name,
    const char **out_entry,
    const unsigned char **dd_code, size_t *dd_size,
    const unsigned char **cv_code, size_t *cv_size,
    const unsigned char **up_code, size_t *up_size)
{
    SDL_GPUShaderFormat avail = SDL_GetGPUShaderFormats(dev);
    if ((avail & SDL_GPU_SHADERFORMAT_DXIL) &&
        bplus_dedither_dxil_size > 1u && bplus_conv3x3_dxil_size > 1u && bplus_upscale_dxil_size > 1u) {
        *out_fmt = SDL_GPU_SHADERFORMAT_DXIL;
        *out_fmt_name = "DXIL";
        *out_entry = "main";
        *dd_code = bplus_dedither_dxil; *dd_size = bplus_dedither_dxil_size;
        *cv_code = bplus_conv3x3_dxil;  *cv_size = bplus_conv3x3_dxil_size;
        *up_code = bplus_upscale_dxil;  *up_size = bplus_upscale_dxil_size;
        return 1;
    }
    if ((avail & SDL_GPU_SHADERFORMAT_SPIRV) &&
        bplus_dedither_spv_size > 1u && bplus_conv3x3_spv_size > 1u && bplus_upscale_spv_size > 1u) {
        *out_fmt = SDL_GPU_SHADERFORMAT_SPIRV;
        *out_fmt_name = "SPIR-V";
        *out_entry = "main";
        *dd_code = bplus_dedither_spv; *dd_size = bplus_dedither_spv_size;
        *cv_code = bplus_conv3x3_spv;  *cv_size = bplus_conv3x3_spv_size;
        *up_code = bplus_upscale_spv;  *up_size = bplus_upscale_spv_size;
        return 1;
    }
    if ((avail & SDL_GPU_SHADERFORMAT_MSL) &&
        bplus_dedither_msl_size > 1u && bplus_conv3x3_msl_size > 1u && bplus_upscale_msl_size > 1u) {
        *out_fmt = SDL_GPU_SHADERFORMAT_MSL;
        *out_fmt_name = "MSL";
        *out_entry = "main0";
        *dd_code = bplus_dedither_msl; *dd_size = bplus_dedither_msl_size;
        *cv_code = bplus_conv3x3_msl;  *cv_size = bplus_conv3x3_msl_size;
        *up_code = bplus_upscale_msl;  *up_size = bplus_upscale_msl_size;
        return 1;
    }
    fprintf(stderr, "[BPLUS_GPU] no matching shader bytecode for device formats=0x%x\n", (unsigned)avail);
    return 0;
}

static int upload_model_buffers(EcBplusGpu *ctx)
{
    size_t w_sz = ctx->model.total_mat4 * 16u * sizeof(float);
    size_t b_sz = ctx->model.total_vec4 * 4u * sizeof(float);
    if (w_sz == 0 || b_sz == 0 || w_sz > UINT32_MAX || b_sz > UINT32_MAX || w_sz + b_sz > UINT32_MAX)
        return 0;

    Uint32 w_bytes = (Uint32)w_sz;
    Uint32 b_bytes = (Uint32)b_sz;

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
    bci.size = w_bytes;
    ctx->buf_w = SDL_CreateGPUBuffer(ctx->dev, &bci);
    bci.size = b_bytes;
    ctx->buf_b = SDL_CreateGPUBuffer(ctx->dev, &bci);
    if (!ctx->buf_w || !ctx->buf_b) {
        fprintf(stderr, "[BPLUS_GPU] SDL_CreateGPUBuffer failed: %s\n", SDL_GetError());
        return 0;
    }

    SDL_GPUTransferBufferCreateInfo tbci;
    SDL_zero(tbci);
    tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbci.size = w_bytes + b_bytes;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(ctx->dev, &tbci);
    if (!tb) {
        fprintf(stderr, "[BPLUS_GPU] model transfer buffer failed: %s\n", SDL_GetError());
        return 0;
    }

    void *mapped = SDL_MapGPUTransferBuffer(ctx->dev, tb, false);
    if (!mapped) {
        fprintf(stderr, "[BPLUS_GPU] SDL_MapGPUTransferBuffer failed: %s\n", SDL_GetError());
        SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
        return 0;
    }
    memcpy(mapped, ctx->model.weights_mat4, w_bytes);
    memcpy((uint8_t *)mapped + w_bytes, ctx->model.biases_vec4, b_bytes);
    SDL_UnmapGPUTransferBuffer(ctx->dev, tb);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(ctx->dev);
    if (!cmd) {
        SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
        return 0;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src;
    SDL_GPUBufferRegion dst;

    SDL_zero(src);
    SDL_zero(dst);
    src.transfer_buffer = tb;
    src.offset = 0;
    dst.buffer = ctx->buf_w;
    dst.offset = 0;
    dst.size = w_bytes;
    SDL_UploadToGPUBuffer(copy, &src, &dst, false);

    src.offset = w_bytes;
    dst.buffer = ctx->buf_b;
    dst.offset = 0;
    dst.size = b_bytes;
    SDL_UploadToGPUBuffer(copy, &src, &dst, false);

    SDL_EndGPUCopyPass(copy);
    bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(ctx->dev, tb);
    if (!ok) {
        fprintf(stderr, "[BPLUS_GPU] model upload submit failed: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

static void release_sized_resources(EcBplusGpu *ctx)
{
    if (!ctx) return;
    if (ctx->renderer)
        (void)SDL_FlushRenderer(ctx->renderer);
    if (ctx->dev)
        (void)SDL_WaitForGPUIdle(ctx->dev);

    /* Destroy wrapping SDL_Texture before releasing underlying external SDL_GPUTexture. */
    if (ctx->output) {
        SDL_DestroyTexture(ctx->output);
        ctx->output = NULL;
    }
    if (ctx->gpu_output) {
        SDL_ReleaseGPUTexture(ctx->dev, ctx->gpu_output);
        ctx->gpu_output = NULL;
    }
    if (ctx->tex_in) {
        SDL_ReleaseGPUTexture(ctx->dev, ctx->tex_in);
        ctx->tex_in = NULL;
    }
    if (ctx->tex_dedither) {
        SDL_ReleaseGPUTexture(ctx->dev, ctx->tex_dedither);
        ctx->tex_dedither = NULL;
    }
    for (unsigned i = 0; i < 3u; ++i) {
        if (ctx->tex_feat[i]) {
            SDL_ReleaseGPUTexture(ctx->dev, ctx->tex_feat[i]);
            ctx->tex_feat[i] = NULL;
        }
    }
    if (ctx->tex_tail) {
        SDL_ReleaseGPUTexture(ctx->dev, ctx->tex_tail);
        ctx->tex_tail = NULL;
    }
    if (ctx->upload_tb) {
        SDL_ReleaseGPUTransferBuffer(ctx->dev, ctx->upload_tb);
        ctx->upload_tb = NULL;
    }
    if (ctx->download_tb) {
        SDL_ReleaseGPUTransferBuffer(ctx->dev, ctx->download_tb);
        ctx->download_tb = NULL;
    }
}

static SDL_GPUTexture *create_2d_tex(
    SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt, SDL_GPUTextureUsageFlags usage,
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
    tci.num_levels = 1;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    return SDL_CreateGPUTexture(dev, &tci);
}

static int ensure_size(EcBplusGpu *ctx, unsigned w, unsigned h)
{
    unsigned scale = ctx->model.scale;
    unsigned out_w = w * scale;
    unsigned out_h = h * scale;
    if (ctx->output && ctx->in_w == w && ctx->in_h == h)
        return 1;
    if (w == 0 || h == 0)
        return 0;

    unsigned g_c = ctx->model.channels / 4u;
    unsigned g_tail = (4u * scale * scale) / 4u;
    unsigned max_g = g_c > g_tail ? g_c : g_tail;
    if (h > 16384u / max_g) {
        fprintf(stderr, "[BPLUS_GPU] stacked 2D height %u exceeds 16384 (h=%u max_g=%u)\n",
                h * max_g, h, max_g);
        return 0;
    }

    release_sized_resources(ctx);

    ctx->tex_in = create_2d_tex(
        ctx->dev, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, w, h);
    ctx->tex_dedither = create_2d_tex(
        ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        w, h);
    for (unsigned i = 0; i < 3u; ++i) {
        ctx->tex_feat[i] = create_2d_tex(
            ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
            w, h * g_c);
    }
    ctx->tex_tail = create_2d_tex(
        ctx->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        w, h * g_tail);

    SDL_GPUTextureCreateInfo out_tci;
    SDL_zero(out_tci);
    out_tci.type = SDL_GPU_TEXTURETYPE_2D;
    out_tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    out_tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    out_tci.width = out_w;
    out_tci.height = out_h;
    out_tci.layer_count_or_depth = 1u;
    out_tci.num_levels = 1u;
    out_tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    ctx->gpu_output = SDL_CreateGPUTexture(ctx->dev, &out_tci);

    if (!ctx->tex_in || !ctx->tex_dedither ||
        !ctx->tex_feat[0] || !ctx->tex_feat[1] || !ctx->tex_feat[2] ||
        !ctx->tex_tail || !ctx->gpu_output) {
        fprintf(stderr, "[BPLUS_GPU] texture creation failed for %ux%u -> %ux%u: %s\n",
                w, h, out_w, out_h, SDL_GetError());
        release_sized_resources(ctx);
        return 0;
    }

    SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) {
        release_sized_resources(ctx);
        return 0;
    }
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, (Sint64)out_w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, (Sint64)out_h);
    SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, ctx->gpu_output);
    ctx->output = SDL_CreateTextureWithProperties(ctx->renderer, props);
    SDL_DestroyProperties(props);
    if (!ctx->output) {
        fprintf(stderr, "[BPLUS_GPU] SDL_CreateTextureWithProperties failed: %s\n", SDL_GetError());
        release_sized_resources(ctx);
        return 0;
    }
    SDL_SetTextureBlendMode(ctx->output, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(ctx->output, SDL_SCALEMODE_NEAREST);

    SDL_GPUTransferBufferCreateInfo utb;
    SDL_zero(utb);
    utb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    utb.size = (Uint32)(w * h * 4u);
    ctx->upload_tb = SDL_CreateGPUTransferBuffer(ctx->dev, &utb);
    if (!ctx->upload_tb) {
        fprintf(stderr, "[BPLUS_GPU] upload transfer buffer failed: %s\n", SDL_GetError());
        release_sized_resources(ctx);
        return 0;
    }

    ctx->in_w = w;
    ctx->in_h = h;
    ctx->out_w = out_w;
    ctx->out_h = out_h;
    ctx->metrics.input_width = w;
    ctx->metrics.input_height = h;
    ctx->metrics.output_width = out_w;
    ctx->metrics.output_height = out_h;
    ctx->metrics.scale = scale;
    return 1;
}

static void dispatch_conv(
    const EcBplusGpu *ctx, SDL_GPUCommandBuffer *cmd, unsigned layer_idx,
    SDL_GPUTexture *in_tex, SDL_GPUTexture *out_tex, SDL_GPUTexture *res_tex,
    int act, int add_res)
{
    const LayerDesc *L = &ctx->model.layers[layer_idx];

    SDL_GPUStorageTextureReadWriteBinding rw;
    SDL_zero(rw);
    rw.texture = out_tex;
    rw.mip_level = 0;
    rw.layer = 0;
    rw.cycle = false;

    SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
    SDL_BindGPUComputePipeline(pass, ctx->pipe_conv);

    SDL_GPUTexture *ro_tex[2] = { in_tex, res_tex ? res_tex : in_tex };
    SDL_BindGPUComputeStorageTextures(pass, 0, ro_tex, 2);

    SDL_GPUBuffer *ro_buf[2] = { ctx->buf_w, ctx->buf_b };
    SDL_BindGPUComputeStorageBuffers(pass, 0, ro_buf, 2);

    ConvUniforms u;
    memset(&u, 0, sizeof(u));
    u.u_width = (int32_t)ctx->in_w;
    u.u_height = (int32_t)ctx->in_h;
    u.u_g_in = (int32_t)L->g_in;
    u.u_g_out = (int32_t)L->g_out;
    u.u_w_offset = (int32_t)L->w_offset;
    u.u_b_offset = (int32_t)L->b_offset;
    u.u_act = (int32_t)act;
    u.u_add_res = (int32_t)add_res;
    u.u_slope = ctx->model.slope;
    SDL_PushGPUComputeUniformData(cmd, 0, &u, (Uint32)sizeof(u));

    Uint32 wg_x = (Uint32)((ctx->in_w + BPLUS_TW - 1u) / BPLUS_TW);
    Uint32 wg_y = (Uint32)((ctx->in_h + BPLUS_TH - 1u) / BPLUS_TH);
    Uint32 wg_z = (Uint32)((L->g_out + BPLUS_GOK - 1u) / BPLUS_GOK);
    SDL_DispatchGPUCompute(pass, wg_x, wg_y, wg_z);
    SDL_EndGPUComputePass(pass);
}

EcBplusGpu *ec_bplus_gpu_create(SDL_Renderer *renderer, const char *weights_path, double budget_ms)
{
    SDL_GPUDevice *dev = renderer ? SDL_GetGPURendererDevice(renderer) : NULL;
    if (!dev) {
        fprintf(stderr, "[BPLUS_GPU] requires SDL gpu renderer\n");
        return NULL;
    }

    SDL_GPUShaderFormat fmt = 0;
    const char *fmt_name = NULL;
    const char *entry = NULL;
    const unsigned char *dd_code = NULL, *cv_code = NULL, *up_code = NULL;
    size_t dd_size = 0, cv_size = 0, up_size = 0;
    if (!select_shader_format(dev, &fmt, &fmt_name, &entry,
                              &dd_code, &dd_size, &cv_code, &cv_size, &up_code, &up_size))
        return NULL;

    if (!SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ)) {
        fprintf(stderr, "[BPLUS_GPU] device lacks 2D B8G8R8A8_UNORM compute storage read support\n");
        return NULL;
    }
    if (!SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) {
        fprintf(stderr, "[BPLUS_GPU] device lacks 2D R16G16B16A16_FLOAT compute storage read/write support\n");
        return NULL;
    }
    if (!SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) {
        fprintf(stderr, "[BPLUS_GPU] device lacks 2D R8G8B8A8_UNORM sampler + storage write support\n");
        return NULL;
    }

    EcBplusGpu *ctx = (EcBplusGpu *)calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->renderer = renderer;
    ctx->dev = dev;
    ctx->budget_ms = budget_ms;
    ctx->intensity = 1.0f;

    if (!load_ecbp_model(weights_path, &ctx->model)) {
        free(ctx);
        return NULL;
    }

    SDL_GPUComputePipelineCreateInfo pci;

    SDL_zero(pci);
    pci.code = dd_code;
    pci.code_size = dd_size;
    pci.entrypoint = entry;
    pci.format = fmt;
    pci.num_readonly_storage_textures = 1;
    pci.num_readwrite_storage_textures = 1;
    pci.num_uniform_buffers = 1;
    pci.threadcount_x = 8;
    pci.threadcount_y = 8;
    pci.threadcount_z = 1;
    ctx->pipe_dedither = SDL_CreateGPUComputePipeline(dev, &pci);

    SDL_zero(pci);
    pci.code = cv_code;
    pci.code_size = cv_size;
    pci.entrypoint = entry;
    pci.format = fmt;
    pci.num_readonly_storage_textures = 2;
    pci.num_readonly_storage_buffers = 2;
    pci.num_readwrite_storage_textures = 1;
    pci.num_uniform_buffers = 1;
    pci.threadcount_x = 16;
    pci.threadcount_y = 4;
    pci.threadcount_z = 1;
    ctx->pipe_conv = SDL_CreateGPUComputePipeline(dev, &pci);

    SDL_zero(pci);
    pci.code = up_code;
    pci.code_size = up_size;
    pci.entrypoint = entry;
    pci.format = fmt;
    pci.num_readonly_storage_textures = 2;
    pci.num_readwrite_storage_textures = 1;
    pci.num_uniform_buffers = 1;
    pci.threadcount_x = 8;
    pci.threadcount_y = 8;
    pci.threadcount_z = 1;
    ctx->pipe_upscale = SDL_CreateGPUComputePipeline(dev, &pci);

    if (!ctx->pipe_dedither || !ctx->pipe_conv || !ctx->pipe_upscale) {
        fprintf(stderr, "[BPLUS_GPU] SDL_CreateGPUComputePipeline failed: %s\n", SDL_GetError());
        ec_bplus_gpu_destroy(ctx);
        return NULL;
    }

    if (!upload_model_buffers(ctx)) {
        ec_bplus_gpu_destroy(ctx);
        return NULL;
    }

    const char *sync_env = getenv("EC_BPLUS_SYNC_TIMING");
    ctx->sync_timing = (sync_env && strcmp(sync_env, "1") == 0);
    ctx->samples_ms = (double *)calloc(BPLUS_MAX_SAMPLES, sizeof(double));
    ctx->metrics.time_elapsed_available = (ctx->sync_timing || ctx->budget_ms > 0.0);
    ctx->metrics.scale = ctx->model.scale;

    const char *drv = SDL_GetGPUDeviceDriver(dev);
    const char *dev_name = SDL_GetStringProperty(
        SDL_GetGPUDeviceProperties(dev), SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown");
    fprintf(stderr,
            "[BPLUS_GPU] driver=%s device=\"%s\" fmt=%s | ch=%u blocks=%u scale=%ux | budget=%.2f ms sync=%d\n",
            drv ? drv : "unknown", dev_name ? dev_name : "unknown", fmt_name,
            ctx->model.channels, ctx->model.num_blocks, ctx->model.scale,
            ctx->budget_ms, ctx->sync_timing);
    return ctx;
}

void ec_bplus_gpu_destroy(EcBplusGpu *ctx)
{
    if (!ctx) return;

    release_sized_resources(ctx);

    if (ctx->dev) {
        if (ctx->buf_w) SDL_ReleaseGPUBuffer(ctx->dev, ctx->buf_w);
        if (ctx->buf_b) SDL_ReleaseGPUBuffer(ctx->dev, ctx->buf_b);
        if (ctx->pipe_dedither) SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_dedither);
        if (ctx->pipe_conv) SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_conv);
        if (ctx->pipe_upscale) SDL_ReleaseGPUComputePipeline(ctx->dev, ctx->pipe_upscale);
    }

    EcBplusMetrics m = ctx->metrics;
    finalize_stats(ctx, &m);

    const char *timings_path = getenv("EC_BPLUS_TIMINGS");
    if (timings_path && *timings_path && ctx->samples_ms) {
        FILE *fp = fopen(timings_path, "wb");
        if (fp) {
            fprintf(fp, "sample_idx,gpu_ms\n");
            for (unsigned i = 0; i < ctx->sample_count; ++i)
                fprintf(fp, "%u,%.6f\n", i, ctx->samples_ms[i]);
            fclose(fp);
        }
    }

    fprintf(stderr,
            "[BPLUS_GPU] frames=%llu fallback=%llu samples=%u p50_ms=%.4f p99_ms=%.4f mean_ms=%.4f output=%ux%u\n",
            (unsigned long long)m.frames, (unsigned long long)m.fallback_frames,
            ctx->sample_count, m.p50_gpu_ms, m.p99_gpu_ms, m.mean_gpu_ms,
            ctx->out_w, ctx->out_h);

    free(ctx->samples_ms);
    free_ecbp_model(&ctx->model);
    free(ctx);
}

int ec_bplus_gpu_readback(EcBplusGpu *ctx, void *argb, size_t pitch_bytes)
{
    if (!ctx || !ctx->dev || !ctx->gpu_output || !argb ||
        ctx->out_w == 0 || ctx->out_h == 0 ||
        pitch_bytes < (size_t)ctx->out_w * 4u || pitch_bytes > INT_MAX)
        return 0;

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
        uint32_t *dst_row = (uint32_t *)((uint8_t *)argb + (size_t)y * pitch_bytes);
        for (unsigned x = 0; x < ctx->out_w; ++x) {
            const uint8_t *px = src_row + (size_t)x * 4u;
            dst_row[x] = ((uint32_t)px[3] << 24) | ((uint32_t)px[0] << 16) |
                         ((uint32_t)px[1] << 8) | (uint32_t)px[2];
        }
    }

    SDL_UnmapGPUTransferBuffer(ctx->dev, ctx->download_tb);
    return 1;
}

void ec_bplus_gpu_metrics(const EcBplusGpu *ctx, EcBplusMetrics *out)
{
    if (!out) return;
    if (!ctx) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = ctx->metrics;
    finalize_stats((EcBplusGpu *)ctx, out);
}

static void maybe_capture_diagnostic(EcBplusGpu *ctx, const uint32_t *argb,
                                     int width, int height, int stride_px)
{
    const char *cap_out = getenv("EC_BPLUS_CAPTURE");
    if (!cap_out || !*cap_out) return;

    uint64_t target_frame = 1u;
    const char *at = getenv("EC_BPLUS_CAPTURE_AT");
    if (at && *at) {
        char *end = NULL;
        unsigned long long v = strtoull(at, &end, 10);
        if (!end || *end) return;
        target_frame = (uint64_t)v;
    }
    if (ctx->metrics.frames != target_frame)
        return;

    const char *cap_in = getenv("EC_BPLUS_CAPTURE_IN");
    if (cap_in && *cap_in)
        (void)png_write_argb(cap_in, argb, width, height, stride_px);

    uint32_t *gpu = (uint32_t *)malloc((size_t)ctx->out_w * ctx->out_h * sizeof(uint32_t));
    if (gpu) {
        if (ec_bplus_gpu_readback(ctx, gpu, (size_t)ctx->out_w * sizeof(uint32_t))) {
            if (png_write_argb(cap_out, gpu, (int)ctx->out_w, (int)ctx->out_h, (int)ctx->out_w) == 0) {
                fprintf(stderr, "[BPLUS_CAPTURE] frame=%llu wrote %s (%ux%u)\n",
                        (unsigned long long)ctx->metrics.frames, cap_out, ctx->out_w, ctx->out_h);
            }
        }
        free(gpu);
    }
}

void ec_bplus_gpu_set_intensity(EcBplusGpu *ctx, float intensity)
{
    if (!ctx) return;
    if (intensity < 0.0f) intensity = 0.0f;
    if (intensity > 4.0f) intensity = 4.0f;
    ctx->intensity = intensity;
}

void ec_bplus_gpu_set_dedither(EcBplusGpu *ctx, EcBplusDeditherMode mode)
{
    if (!ctx) return;
    if (mode != EC_BPLUS_DEDITHER_OFF &&
        mode != EC_BPLUS_DEDITHER_CBOD &&
        mode != EC_BPLUS_DEDITHER_BOTH)
        mode = EC_BPLUS_DEDITHER_OFF;
    ctx->dedither_mode = mode;
    if (mode != EC_BPLUS_DEDITHER_OFF) {
        fprintf(stderr, "[BPLUS_GPU] pre-dedither=%s enabled (native pre-upscale pass)\n",
                mode == EC_BPLUS_DEDITHER_BOTH ? "both" : "cbod");
    }
}

SDL_Texture *ec_bplus_gpu_process(EcBplusGpu *ctx, const uint32_t *argb,
                                  int width, int height, int stride_px)
{
    if (!ctx || ctx->failed || !argb || width <= 0 || height <= 0 || stride_px < width)
        return NULL;

    if (ctx->budget_ms > 0.0 && ctx->metrics.timed_samples >= 10u &&
        ctx->metrics.last_gpu_ms > ctx->budget_ms) {
        ctx->metrics.fallback_frames++;
        return NULL;
    }

    if (!ensure_size(ctx, (unsigned)width, (unsigned)height)) {
        ctx->metrics.fallback_frames++;
        return NULL;
    }

    if (!SDL_FlushRenderer(ctx->renderer)) {
        ctx->metrics.fallback_frames++;
        return NULL;
    }

    int measure_frame = ctx->sync_timing ||
        (ctx->budget_ms > 0.0 && (ctx->metrics.frames < 15u || (ctx->metrics.frames % 60u) == 0u));

    Uint64 t0 = 0;
    if (measure_frame) {
        (void)SDL_WaitForGPUIdle(ctx->dev);
        t0 = SDL_GetPerformanceCounter();
    }

    uint8_t *dst_px = (uint8_t *)SDL_MapGPUTransferBuffer(ctx->dev, ctx->upload_tb, true);
    if (!dst_px) {
        ctx->metrics.fallback_frames++;
        return NULL;
    }
    size_t row_bytes = (size_t)width * 4u;
    for (int y = 0; y < height; ++y) {
        memcpy(dst_px + (size_t)y * row_bytes,
               argb + (size_t)y * stride_px,
               row_bytes);
    }
    SDL_UnmapGPUTransferBuffer(ctx->dev, ctx->upload_tb);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(ctx->dev);
    if (!cmd) {
        ctx->metrics.fallback_frames++;
        return NULL;
    }

    /* Upload native ARGB8888 (little-endian B,G,R,A bytes -> B8G8R8A8_UNORM) into slice 0 */
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo tti;
    SDL_GPUTextureRegion reg;
    SDL_zero(tti);
    SDL_zero(reg);
    tti.transfer_buffer = ctx->upload_tb;
    tti.pixels_per_row = (Uint32)width;
    tti.rows_per_layer = (Uint32)height;
    reg.texture = ctx->tex_in;
    reg.w = (Uint32)width;
    reg.h = (Uint32)height;
    reg.d = 1u;
    SDL_UploadToGPUTexture(copy, &tti, &reg, true);
    SDL_EndGPUCopyPass(copy);

    /* Optional pre-upscale GPU de-dither pass (CBOD / SGENPT-MIX) */
    SDL_GPUTexture *src_tex = ctx->tex_in;
    if (ctx->dedither_mode != EC_BPLUS_DEDITHER_OFF) {
        SDL_GPUStorageTextureReadWriteBinding rw;
        SDL_zero(rw);
        rw.texture = ctx->tex_dedither;
        rw.cycle = false;
        SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
        SDL_BindGPUComputePipeline(pass, ctx->pipe_dedither);
        SDL_BindGPUComputeStorageTextures(pass, 0, &ctx->tex_in, 1);

        DeditherUniforms dd;
        memset(&dd, 0, sizeof(dd));
        dd.u_width = width;
        dd.u_height = height;
        dd.u_mode = (int32_t)ctx->dedither_mode;
        SDL_PushGPUComputeUniformData(cmd, 0, &dd, (Uint32)sizeof(dd));
        SDL_DispatchGPUCompute(pass, (Uint32)((width + 7) / 8), (Uint32)((height + 7) / 8), 1u);
        SDL_EndGPUComputePass(pass);
        src_tex = ctx->tex_dedither;
    }

    /* Compute passes: head -> N residual blocks -> tail */
    dispatch_conv(ctx, cmd, 0u, src_tex, ctx->tex_feat[0], NULL, 1, 0);

    unsigned res_idx = 0u;
    for (unsigned b = 0u; b < ctx->model.num_blocks; ++b) {
        unsigned tmp_idx = (res_idx + 1u) % 3u;
        unsigned nxt_idx = (res_idx + 2u) % 3u;
        dispatch_conv(ctx, cmd, 1u + b * 2u, ctx->tex_feat[res_idx], ctx->tex_feat[tmp_idx], NULL, 1, 0);
        dispatch_conv(ctx, cmd, 1u + b * 2u + 1u, ctx->tex_feat[tmp_idx], ctx->tex_feat[nxt_idx],
                      ctx->tex_feat[res_idx], 0, 1);
        res_idx = nxt_idx;
    }

    dispatch_conv(ctx, cmd, 1u + 2u * ctx->model.num_blocks, ctx->tex_feat[res_idx], ctx->tex_tail, NULL, 0, 0);

    /* Final PixelShuffle + exact bilinear residual composite */
    {
        SDL_GPUStorageTextureReadWriteBinding rw;
        SDL_zero(rw);
        rw.texture = ctx->gpu_output;
        rw.cycle = true;
        SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &rw, 1, NULL, 0);
        SDL_BindGPUComputePipeline(pass, ctx->pipe_upscale);
        SDL_GPUTexture *ro[2] = { src_tex, ctx->tex_tail };
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);

        UpscaleUniforms up;
        memset(&up, 0, sizeof(up));
        up.u_in_w = width;
        up.u_in_h = height;
        up.u_scale = (int32_t)ctx->model.scale;
        up.u_intensity = ctx->intensity;
        SDL_PushGPUComputeUniformData(cmd, 0, &up, (Uint32)sizeof(up));
        SDL_DispatchGPUCompute(pass, (Uint32)((ctx->out_w + 7u) / 8u), (Uint32)((ctx->out_h + 7u) / 8u), 1u);
        SDL_EndGPUComputePass(pass);
    }

    if (measure_frame) {
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) {
            fprintf(stderr, "[BPLUS_GPU] submit+fence failed: %s; retaining native fallback\n", SDL_GetError());
            ctx->failed = 1;
            ctx->metrics.fallback_frames++;
            return NULL;
        }
        bool waited = SDL_WaitForGPUFences(ctx->dev, true, &fence, 1);
        SDL_ReleaseGPUFence(ctx->dev, fence);
        if (!waited) {
            fprintf(stderr, "[BPLUS_GPU] wait fence failed: %s; retaining native fallback\n", SDL_GetError());
            ctx->failed = 1;
            ctx->metrics.fallback_frames++;
            return NULL;
        }
        Uint64 t1 = SDL_GetPerformanceCounter();
        double ms = (double)(t1 - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        record_sample_ms(ctx, ms);
    } else {
        if (!SDL_SubmitGPUCommandBuffer(cmd)) {
            fprintf(stderr, "[BPLUS_GPU] submit failed: %s; retaining native fallback\n", SDL_GetError());
            ctx->failed = 1;
            ctx->metrics.fallback_frames++;
            return NULL;
        }
    }

    ctx->metrics.frames++;
    maybe_capture_diagnostic(ctx, argb, width, height, stride_px);
    return ctx->output;
}
