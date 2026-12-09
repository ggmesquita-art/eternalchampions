/*
 * ec_shader_chain.c — cadeia multi-pass de shaders RetroArch (.slangp + .slang) sobre SDL_gpu.
 *
 * Host-only: nunca altera estado do jogo. Aplicada no fim de ec_video_present_gpu.
 *
 * Convencoes (iguais as do RetroArch Slang):
 *   - Source/SourceSize = entrada do passe (passe 0: saida B+/Modo C ou o frame nativo).
 *   - Original/OriginalSize = frame nativo. PassPrevK* = saida do passe (idx-K); PassPrev{idx+1} = Original.
 *   - Pass{K}* = saida do passe K (1-based: Pass1 = shader0). <alias>* = saida do passe aliased.
 */

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ec_shader_chain.h"

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)

#include <ctype.h>
#include <math.h>
#include <png.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include "shader_chain_builtins.h"

#ifndef _MSC_VER
#include <strings.h>
#define _stricmp strcasecmp
#endif

#define SC_MAX_PASSES   32
#define SC_MAX_PARAMS   512
#define SC_MAX_LUTS     16
#define SC_MAX_OVERRIDE 128
#define SC_PATH         1024
#define SC_MAX_UNITS    16

enum { SC_SCALE_SOURCE = 0, SC_SCALE_VIEWPORT = 1, SC_SCALE_ABSOLUTE = 2 };
enum { SC_WRAP_BORDER = 0, SC_WRAP_EDGE = 1, SC_WRAP_REPEAT = 2, SC_WRAP_MIRROR = 3 };

/* ------------------------------------------------------------------------- */
/* Tipos                                                                      */
/* ------------------------------------------------------------------------- */

typedef struct { char name[64]; char desc[96]; float def, minv, maxv, step, value; } ScParam;
typedef struct { char name[64]; char path[SC_PATH]; int linear, mipmap, wrap; } ScLut;
typedef struct { char name[64]; float value; int prio; } ScOverride;

typedef struct {
    char   path[SC_PATH];
    char   alias[64];
    char  *body;            /* fonte ja lido (com #include expandido) */
    int    version;         /* 0 = nao declarado */
    int    linear, wrap, mipmap, float_fb, srgb_fb, frame_count_mod;
    int    type_x, type_y;  /* -1 = nao informado */
    float  scale_x, scale_y;
    int    has_scale_x, has_scale_y;
    /* saida */
    int    out_w, out_h;
    /* SDL_gpu */
    const ScBuiltinShader   *gpu_sh;
    SDL_GPUGraphicsPipeline *gpu_pipe;
    SDL_GPUTexture          *gpu_out_tex;
    int                      gpu_cw, gpu_ch, gpu_cfmt;
} ScPass;

typedef struct {
    char name[128];
    char dir[SC_PATH];
    char file[SC_PATH];
    int  npass;
    ScPass pass[SC_MAX_PASSES];
    int  nlut;
    ScLut lut[SC_MAX_LUTS];
    SDL_GPUTexture *lut_gpu_tex[SC_MAX_LUTS];
    int  lut_w[SC_MAX_LUTS], lut_h[SC_MAX_LUTS];
    int  nparam;
    ScParam param[SC_MAX_PARAMS];
    /* extensoes ec_* */
    int    bplus_enable;                 /* -1 ausente */
    char   bplus_model[SC_PATH];
    char   bplus_dedither[16];
    double bplus_intensity;              /* <0 ausente */
    int    has_bplus;
} ScPreset;

/* ------------------------------------------------------------------------- */
/* Estado global                                                              */
/* ------------------------------------------------------------------------- */

typedef struct { char key[96]; char val[SC_PATH]; int used; } ScKv;

static char       s_cli_preset[SC_PATH];
static int        s_cli_preset_set;
static char       s_set_preset[SC_PATH];
static char       s_set_params[2048];
static char       s_cli_params[2048];
static int        s_resolved;
static int        s_active;
static int        s_failed;
static ScPreset  *s_pre;
static ScOverride s_ov[SC_MAX_OVERRIDE];
static int        s_nov;

static SDL_Texture  *s_output;
static int           s_out_w, s_out_h;
static uint32_t      s_frames;
static int           s_vp_w, s_vp_h;

/* ------------------------------------------------------------------------- */
/* Utilitarios de texto                                                       */
/* ------------------------------------------------------------------------- */

static char *sc_trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) ++s;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void sc_copy(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static int sc_file_exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}

static int sc_is_abs(const char *p)
{
    return p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':');
}

static void sc_join(const char *dir, const char *rel, char *out, size_t cap)
{
    if (sc_is_abs(rel) || !dir || !*dir) snprintf(out, cap, "%s", rel);
    else snprintf(out, cap, "%s/%s", dir, rel);
}

static void sc_dirname(const char *path, char *out, size_t cap)
{
    sc_copy(out, cap, path);
    char *s1 = strrchr(out, '/');
    char *s2 = strrchr(out, '\\');
    char *s = (s1 > s2) ? s1 : s2;
    if (s) *s = '\0'; else out[0] = '\0';
}

static char *sc_read_file(const char *path, size_t *out_n)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n < 0 || n > 32 * 1024 * 1024) { fclose(fp); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1u);
    if (!buf) { fclose(fp); return NULL; }
    size_t rd = fread(buf, 1, (size_t)n, fp);
    fclose(fp);
    buf[rd] = '\0';
    if (out_n) *out_n = rd;
    return buf;
}

static void sc_warn_once(const char *fmt, ...)
{
    static char seen[128][160];
    static int nseen;
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    for (int i = 0; i < nseen; ++i)
        if (strcmp(seen[i], msg) == 0) return;
    if (nseen < 128) sc_copy(seen[nseen++], sizeof(seen[0]), msg);
    fprintf(stderr, "[SHADER] aviso: %s\n", msg);
}

static int sc_parse_bool(const char *v)
{
    return (!_stricmp(v, "true") || !strcmp(v, "1") || !_stricmp(v, "yes") || !_stricmp(v, "on"));
}

static int sc_parse_float(const char *v, float *out)
{
    char *end = NULL;
    double d = strtod(v, &end);
    if (end == v || *end != '\0' || !isfinite(d)) return 0;
    *out = (float)d;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Configuracao                                                               */
/* ------------------------------------------------------------------------- */

void ec_shader_chain_set_preset_cli(const char *preset)
{
    if (!preset || !*preset) return;
    sc_copy(s_cli_preset, sizeof(s_cli_preset), preset);
    s_cli_preset_set = 1;
    s_resolved = 0;
}

void ec_shader_chain_add_param_cli(const char *kv)
{
    if (!kv || !*kv) return;
    size_t n = strlen(s_cli_params);
    if (n + strlen(kv) + 2 >= sizeof(s_cli_params)) {
        fprintf(stderr, "[SHADER] aviso: --shader-param '%s' ignorado (buffer de parametros cheio)\n", kv);
        return;
    }
    snprintf(s_cli_params + n, sizeof(s_cli_params) - n, "%s%s", n ? "," : "", kv);
    s_resolved = 0;
}

void ec_shader_chain_set_settings(const char *preset, const char *params)
{
    if (preset) sc_copy(s_set_preset, sizeof(s_set_preset), preset);
    if (params) sc_copy(s_set_params, sizeof(s_set_params), params);
    s_resolved = 0;
}

static void sc_add_overrides(const char *list, int prio)
{
    if (!list || !*list) return;
    char buf[2048];
    sc_copy(buf, sizeof(buf), list);
    char *tok = buf;
    while (tok && *tok) {
        char *next = strchr(tok, ',');
        if (next) *next++ = '\0';
        char *eq = strchr(tok, '=');
        if (eq && s_nov >= SC_MAX_OVERRIDE) {
            sc_warn_once("limite de %d overrides de parametros excedido; extras ignorados", SC_MAX_OVERRIDE);
        } else if (eq) {
            *eq = '\0';
            char *k = sc_trim(tok);
            char *v = sc_trim(eq + 1);
            float f;
            if (*k && sc_parse_float(v, &f)) {
                sc_copy(s_ov[s_nov].name, sizeof(s_ov[s_nov].name), k);
                s_ov[s_nov].value = f;
                s_ov[s_nov].prio = prio;
                ++s_nov;
            } else if (*k) {
                fprintf(stderr, "[SHADER] aviso: parametro invalido '%s=%s'\n", k, v);
            }
        }
        tok = next;
    }
}

/* ------------------------------------------------------------------------- */
/* Parse de .glsl / .glslp (somente texto)                                    */
/* ------------------------------------------------------------------------- */

static char *sc_load_glsl(const char *path, int depth)
{
    size_t n = 0;
    char *src = sc_read_file(path, &n);
    if (!src) return NULL;
    if (depth > 4) return src;
    char dir[SC_PATH];
    sc_dirname(path, dir, sizeof(dir));
    size_t cap = n + 1024, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) { free(src); return NULL; }
    out[0] = '\0';
    char *p = src;
    while (*p) {
        char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) + 1u : strlen(p);
        const char *q = p;
        while (q < p + ll && (*q == ' ' || *q == '\t')) ++q;
        char *inc = NULL;
        if (strncmp(q, "#include", 8) == 0) {
            const char *a = strchr(q, '"');
            const char *b = a ? strchr(a + 1, '"') : NULL;
            if (a && b) {
                char rel[SC_PATH], full[SC_PATH];
                size_t rl = (size_t)(b - a - 1);
                if (rl >= sizeof(rel)) rl = sizeof(rel) - 1;
                memcpy(rel, a + 1, rl);
                rel[rl] = '\0';
                sc_join(dir, rel, full, sizeof(full));
                inc = sc_load_glsl(full, depth + 1);
                if (!inc) fprintf(stderr, "[SHADER] aviso: #include nao encontrado: %s\n", full);
            }
        }
        const char *chunk = inc ? inc : p;
        size_t cl = inc ? strlen(inc) : ll;
        if (len + cl + 2 > cap) {
            cap = (len + cl + 2) * 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) { free(out); free(src); free(inc); return NULL; }
            out = nb;
        }
        memcpy(out + len, chunk, cl);
        len += cl;
        if (inc) { out[len++] = '\n'; }
        out[len] = '\0';
        free(inc);
        p += ll;
    }
    free(src);
    return out;
}

/* Remove a linha #version (guardando o numero) e coleta #pragma parameter. */
static void sc_scan_glsl(ScPreset *pre, ScPass *ps)
{
    char *p = ps->body;
    while (p && *p) {
        char *eol = strchr(p, '\n');
        char *q = p;
        while (*q == ' ' || *q == '\t') ++q;
        if (strncmp(q, "#version", 8) == 0 && (q[8] == ' ' || q[8] == '\t')) {
            int ver = atoi(q + 8);
            int es = strstr(q, " es") != NULL && (!eol || strstr(q, " es") < eol);
            if (ps->version == 0 && ver > 0 && !es) ps->version = ver;
            q[0] = '/'; q[1] = '/';  /* comenta a linha original */
        } else if (strncmp(q, "#pragma name", 12) == 0 && (q[12] == ' ' || q[12] == '\t')) {
            if (!ps->alias[0]) {
                const char *s = q + 12;
                while (*s == ' ' || *s == '\t') ++s;
                int ai = 0;
                while (*s && !isspace((unsigned char)*s) && ai < 63) ps->alias[ai++] = *s++;
                ps->alias[ai] = '\0';
            }
        } else if (strncmp(q, "#pragma parameter", 17) == 0) {
            char line[512];
            size_t ll = eol ? (size_t)(eol - q) : strlen(q);
            if (ll >= sizeof(line)) ll = sizeof(line) - 1;
            memcpy(line, q, ll);
            line[ll] = '\0';
            char name[64] = {0}, desc[96] = {0};
            const char *s = line + 17;
            while (*s == ' ' || *s == '\t') ++s;
            int ni = 0;
            while (*s && !isspace((unsigned char)*s) && ni < 63) name[ni++] = *s++;
            while (*s == ' ' || *s == '\t') ++s;
            if (*s == '"') {
                ++s;
                int di = 0;
                while (*s && *s != '"' && di < 95) desc[di++] = *s++;
                if (*s == '"') ++s;
            }
            float v[4] = {0, 0, 0, 0};
            int nf = sscanf(s, "%f %f %f %f", &v[0], &v[1], &v[2], &v[3]);
            if (name[0] && nf >= 3) {
                int dup = 0;
                for (int i = 0; i < pre->nparam; ++i)
                    if (strcmp(pre->param[i].name, name) == 0) { dup = 1; break; }
                if (!dup && pre->nparam < SC_MAX_PARAMS) {
                    ScParam *pp = &pre->param[pre->nparam++];
                    sc_copy(pp->name, sizeof(pp->name), name);
                    sc_copy(pp->desc, sizeof(pp->desc), desc);
                    pp->def = pp->value = v[0];
                    pp->minv = v[1];
                    pp->maxv = v[2];
                    pp->step = nf >= 4 ? v[3] : 0.0f;
                }
            }
        }
        p = eol ? eol + 1 : NULL;
    }
}

static ScKv *sc_kv_find(ScKv *kv, int n, const char *key)
{
    for (int i = 0; i < n; ++i)
        if (strcmp(kv[i].key, key) == 0) { kv[i].used = 1; return &kv[i]; }
    return NULL;
}

static const char *sc_kv_get(ScKv *kv, int n, const char *fmt, int idx)
{
    char key[96];
    snprintf(key, sizeof(key), fmt, idx);
    ScKv *e = sc_kv_find(kv, n, key);
    return e ? e->val : NULL;
}

static int sc_parse_wrap(const char *v)
{
    if (!v) return SC_WRAP_BORDER;
    if (!strcmp(v, "clamp_to_edge")) return SC_WRAP_EDGE;
    if (!strcmp(v, "repeat")) return SC_WRAP_REPEAT;
    if (!strcmp(v, "mirrored_repeat")) return SC_WRAP_MIRROR;
    return SC_WRAP_BORDER;
}

static int sc_parse_scale_type(const char *v)
{
    if (!v) return -1;
    if (!strcmp(v, "viewport")) return SC_SCALE_VIEWPORT;
    if (!strcmp(v, "absolute")) return SC_SCALE_ABSOLUTE;
    return SC_SCALE_SOURCE;
}

static void sc_free_preset(ScPreset *pre)
{
    if (!pre) return;
    for (int i = 0; i < pre->npass; ++i)
        free(pre->pass[i].body);
    free(pre);
}

static ScPreset *sc_parse_preset(const char *path)
{
    size_t n = 0;
    char *text = sc_read_file(path, &n);
    if (!text) {
        fprintf(stderr, "[SHADER] preset nao encontrado: %s\n", path);
        return NULL;
    }
    int cap = 1024, nkv = 0;
    ScKv *kv = (ScKv *)calloc((size_t)cap, sizeof(ScKv));
    ScPreset *pre = (ScPreset *)calloc(1, sizeof(ScPreset));
    if (!kv || !pre) { free(text); free(kv); free(pre); return NULL; }

    sc_copy(pre->file, sizeof(pre->file), path);
    sc_dirname(path, pre->dir, sizeof(pre->dir));
    {
        const char *b = path;
        const char *s1 = strrchr(path, '/'), *s2 = strrchr(path, '\\');
        const char *s = (s1 > s2) ? s1 : s2;
        if (s) b = s + 1;
        sc_copy(pre->name, sizeof(pre->name), b);
        char *dot = strrchr(pre->name, '.');
        if (dot) *dot = '\0';
    }
    pre->bplus_enable = -1;
    pre->bplus_intensity = -1.0;

    char *line = text;
    while (line && *line) {
        char *eol = strchr(line, '\n');
        if (eol) *eol = '\0';
        char *l = sc_trim(line);
        line = eol ? eol + 1 : NULL;
        if (!*l) continue;
        if (strncmp(l, "#reference", 10) == 0) {
            sc_warn_once("#reference nao suportado em %s (preset ignorado parcialmente)", pre->name);
            continue;
        }
        if (*l == '#' || (l[0] == '/' && l[1] == '/')) continue;
        char *eq = strchr(l, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = sc_trim(l);
        char *v = sc_trim(eq + 1);
        if (*v == '"') {
            ++v;
            char *e = strchr(v, '"');
            if (e) *e = '\0';
        } else {
            char *c = strstr(v, "//");
            if (c) *c = '\0';
            c = strstr(v, " #");
            if (c) *c = '\0';
            v = sc_trim(v);
        }
        if (nkv >= cap) {
            cap *= 2;
            ScKv *nk = (ScKv *)realloc(kv, (size_t)cap * sizeof(ScKv));
            if (!nk) break;
            kv = nk;
        }
        sc_copy(kv[nkv].key, sizeof(kv[nkv].key), k);
        sc_copy(kv[nkv].val, sizeof(kv[nkv].val), v);
        kv[nkv].used = 0;
        ++nkv;
    }

    int ok = 1;
    ScKv *e = sc_kv_find(kv, nkv, "shaders");
    int np = e ? atoi(e->val) : 0;
    if (np < 1 || np > SC_MAX_PASSES) {
        fprintf(stderr, "[SHADER] %s: 'shaders' invalido (%d)\n", path, np);
        ok = 0;
    }
    for (int i = 0; ok && i < np; ++i) {
        ScPass *ps = &pre->pass[i];
        const char *sh = sc_kv_get(kv, nkv, "shader%d", i);
        if (!sh || !*sh) {
            fprintf(stderr, "[SHADER] %s: shader%d ausente\n", path, i);
            ok = 0;
            break;
        }
        sc_join(pre->dir, sh, ps->path, sizeof(ps->path));
        ps->body = sc_load_glsl(ps->path, 0);
        if (!ps->body) {
            fprintf(stderr, "[SHADER] %s: nao foi possivel ler %s\n", path, ps->path);
            ok = 0;
            break;
        }
        pre->npass = i + 1;
        const char *s;
        ps->linear = (s = sc_kv_get(kv, nkv, "filter_linear%d", i)) ? sc_parse_bool(s) : 0;
        ps->wrap = sc_parse_wrap(sc_kv_get(kv, nkv, "wrap_mode%d", i));
        ps->mipmap = (s = sc_kv_get(kv, nkv, "mipmap_input%d", i)) ? sc_parse_bool(s) : 0;
        ps->float_fb = (s = sc_kv_get(kv, nkv, "float_framebuffer%d", i)) ? sc_parse_bool(s) : 0;
        ps->srgb_fb = (s = sc_kv_get(kv, nkv, "srgb_framebuffer%d", i)) ? sc_parse_bool(s) : 0;
        ps->frame_count_mod = (s = sc_kv_get(kv, nkv, "frame_count_mod%d", i)) ? atoi(s) : 0;
        if ((s = sc_kv_get(kv, nkv, "alias%d", i))) sc_copy(ps->alias, sizeof(ps->alias), s);
        ps->type_x = ps->type_y = -1;
        ps->scale_x = ps->scale_y = 1.0f;
        if ((s = sc_kv_get(kv, nkv, "scale_type%d", i))) ps->type_x = ps->type_y = sc_parse_scale_type(s);
        if ((s = sc_kv_get(kv, nkv, "scale_type_x%d", i))) ps->type_x = sc_parse_scale_type(s);
        if ((s = sc_kv_get(kv, nkv, "scale_type_y%d", i))) ps->type_y = sc_parse_scale_type(s);
        float f;
        if ((s = sc_kv_get(kv, nkv, "scale%d", i)) && sc_parse_float(s, &f)) {
            ps->scale_x = ps->scale_y = f;
            ps->has_scale_x = ps->has_scale_y = 1;
        }
        if ((s = sc_kv_get(kv, nkv, "scale_x%d", i)) && sc_parse_float(s, &f)) { ps->scale_x = f; ps->has_scale_x = 1; }
        if ((s = sc_kv_get(kv, nkv, "scale_y%d", i)) && sc_parse_float(s, &f)) { ps->scale_y = f; ps->has_scale_y = 1; }
        sc_scan_glsl(pre, ps);
    }

    /* LUTs */
    if (ok && (e = sc_kv_find(kv, nkv, "textures"))) {
        char list[SC_PATH];
        sc_copy(list, sizeof(list), e->val);
        char *tok = list;
        while (tok && *tok && pre->nlut < SC_MAX_LUTS) {
            char *next = strchr(tok, ';');
            if (next) *next++ = '\0';
            char *nm = sc_trim(tok);
            tok = next;
            if (!*nm) continue;
            ScKv *pe = sc_kv_find(kv, nkv, nm);
            if (!pe) { fprintf(stderr, "[SHADER] %s: textura '%s' sem caminho\n", path, nm); continue; }
            ScLut *lt = &pre->lut[pre->nlut++];
            sc_copy(lt->name, sizeof(lt->name), nm);
            sc_join(pre->dir, pe->val, lt->path, sizeof(lt->path));
            char key[128];
            ScKv *x;
            snprintf(key, sizeof(key), "%s_linear", nm);
            lt->linear = (x = sc_kv_find(kv, nkv, key)) ? sc_parse_bool(x->val) : 1;
            snprintf(key, sizeof(key), "%s_wrap_mode", nm);
            lt->wrap = (x = sc_kv_find(kv, nkv, key)) ? sc_parse_wrap(x->val) : SC_WRAP_BORDER;
            snprintf(key, sizeof(key), "%s_mipmap", nm);
            lt->mipmap = (x = sc_kv_find(kv, nkv, key)) ? sc_parse_bool(x->val) : 0;
        }
    }

    /* extensoes ec_* */
    if (ok) {
        if ((e = sc_kv_find(kv, nkv, "ec_bplus"))) {
            pre->has_bplus = 1;
            if (!e->val[0] || !_stricmp(e->val, "0") || !_stricmp(e->val, "off") ||
                !_stricmp(e->val, "false") || !_stricmp(e->val, "no") ||
                !_stricmp(e->val, "none") || !_stricmp(e->val, "disabled")) {
                pre->bplus_enable = 0;
            } else if (!_stricmp(e->val, "1") || !_stricmp(e->val, "on") || !_stricmp(e->val, "true")) {
                pre->bplus_enable = 1;
            } else {
                char cand[SC_PATH];
                sc_join(pre->dir, e->val, cand, sizeof(cand));
                if (sc_file_exists(cand)) {
                    sc_copy(pre->bplus_model, sizeof(pre->bplus_model), cand);
                    pre->bplus_enable = 1;
                } else if (sc_file_exists(e->val)) {
                    sc_copy(pre->bplus_model, sizeof(pre->bplus_model), e->val);
                    pre->bplus_enable = 1;
                } else {
                    fprintf(stderr, "[SHADER] aviso: ec_bplus='%s' nao existe (relativo a %s); "
                            "B+ do preset desligado\n", e->val, pre->dir);
                    pre->bplus_enable = 0;
                }
            }
        }
        if ((e = sc_kv_find(kv, nkv, "ec_bplus_dedither"))) {
            sc_copy(pre->bplus_dedither, sizeof(pre->bplus_dedither), e->val);
            pre->has_bplus = 1;
        }
        if ((e = sc_kv_find(kv, nkv, "ec_bplus_intensity"))) {
            float f;
            if (sc_parse_float(e->val, &f)) { pre->bplus_intensity = f; pre->has_bplus = 1; }
        }
        /* chaves conhecidas e ignoradas */
        sc_kv_find(kv, nkv, "feedback_pass");
        sc_kv_find(kv, nkv, "parameters");
        sc_kv_find(kv, nkv, "name");
    }

    /* demais chaves: overrides de #pragma parameter ou desconhecidas */
    if (ok) {
        for (int i = 0; i < nkv; ++i) {
            if (kv[i].used) continue;
            int pi = -1;
            for (int j = 0; j < pre->nparam; ++j)
                if (strcmp(pre->param[j].name, kv[i].key) == 0) { pi = j; break; }
            float f;
            if (pi >= 0 && sc_parse_float(kv[i].val, &f))
                pre->param[pi].value = f;
            else
                sc_warn_once("chave desconhecida ignorada em %s: %s", pre->name, kv[i].key);
        }
    }

    free(kv);
    free(text);
    if (!ok) { sc_free_preset(pre); return NULL; }
    return pre;
}

/* ------------------------------------------------------------------------- */
/* Resolucao (preset: CLI > env > settings)                                   */
/* ------------------------------------------------------------------------- */

static int sc_try_path(const char *cand, char *out, size_t cap)
{
    if (sc_file_exists(cand)) { sc_copy(out, cap, cand); return 1; }
    return 0;
}

static int sc_ends_with_ci(const char *s, const char *suf)
{
    size_t ls = strlen(s), luf = strlen(suf);
    return ls >= luf && _stricmp(s + ls - luf, suf) == 0;
}

static int sc_sibling_with_ext(const char *path, const char *old_ext, const char *new_ext, char *out, size_t cap)
{
    if (!sc_ends_with_ci(path, old_ext)) return 0;
    size_t stem_len = strlen(path) - strlen(old_ext);
    if (stem_len + strlen(new_ext) + 1 > cap) return 0;
    memcpy(out, path, stem_len);
    strcpy(out + stem_len, new_ext);
    return sc_file_exists(out);
}

static int sc_find_preset(const char *name, char *out, size_t cap)
{
    if (sc_try_path(name, out, cap))
        return 1;
    const char *base = SDL_GetBasePath();
    const char *prefixes[4] = { "", "../../", "../", base ? base : "" };
    char exe_up[SC_PATH] = "";
    if (base) snprintf(exe_up, sizeof(exe_up), "%s../../", base);
    const char *roots[] = { "assets/shaders/presets/", "assets/shaders/libretro-slang/" };
    char cand[SC_PATH * 2];
    int has_ext = sc_ends_with_ci(name, ".slangp") || sc_ends_with_ci(name, ".glslp");
    for (int r = 0; r < 2; ++r) {
        for (int p = 0; p < 5; ++p) {
            const char *pre = (p < 4) ? prefixes[p] : exe_up;
            snprintf(cand, sizeof(cand), "%s%s%s%s", pre, roots[r], name, has_ext ? "" : ".slangp");
            if (sc_try_path(cand, out, cap)) return 1;
        }
    }
    return 0;
}

static void sc_resolve(void)
{
    s_resolved = 1;
    s_active = 0;
    sc_free_preset(s_pre);
    s_pre = NULL;

    const char *chosen = NULL;
    if (s_cli_preset_set) chosen = s_cli_preset;
    else {
        const char *env = getenv("EC_SHADER_PRESET");
        if (env && *env) chosen = env;
        else if (s_set_preset[0]) chosen = s_set_preset;
    }
    if (!chosen || !*chosen || !_stricmp(chosen, "off") || !strcmp(chosen, "0") || !_stricmp(chosen, "none"))
        return;

    char sib[SC_PATH];
    if (sc_ends_with_ci(chosen, ".glslp")) {
        if (sc_sibling_with_ext(chosen, ".glslp", ".slangp", sib, sizeof(sib))) {
            fprintf(stderr, "[SHADER] aviso: '%s' convertido para '%s'\n", chosen, sib);
            chosen = sib;
        } else {
            fprintf(stderr, "[SHADER] presets .glslp legados nao sao mais suportados; use .slangp (%s)\n", chosen);
            return;
        }
    }

    char path[SC_PATH];
    if (!sc_find_preset(chosen, path, sizeof(path))) {
        fprintf(stderr, "[SHADER] preset '%s' nao encontrado (cadeia desativada)\n", chosen);
        return;
    }
    if (sc_ends_with_ci(path, ".glslp")) {
        fprintf(stderr, "[SHADER] presets .glslp legados nao sao mais suportados; use .slangp (%s)\n", path);
        return;
    }
    ScPreset *pre = sc_parse_preset(path);
    if (!pre) {
        fprintf(stderr, "[SHADER] falha ao ler preset '%s' (cadeia desativada)\n", path);
        return;
    }

    /* overrides: settings(1) < env(2) < CLI(3), o ultimo vence */
    s_nov = 0;
    sc_add_overrides(s_set_params, 1);
    sc_add_overrides(getenv("EC_SHADER_PARAMS"), 2);
    sc_add_overrides(s_cli_params, 3);
    for (int prio = 1; prio <= 3; ++prio) {
        for (int i = 0; i < s_nov; ++i) {
            if (s_ov[i].prio != prio) continue;
            int found = 0;
            for (int j = 0; j < pre->nparam; ++j)
                if (strcmp(pre->param[j].name, s_ov[i].name) == 0) {
                    pre->param[j].value = s_ov[i].value;
                    found = 1;
                    break;
                }
            if (!found) sc_warn_once("parametro '%s' nao existe no preset %s", s_ov[i].name, pre->name);
        }
    }
    s_pre = pre;
    s_active = 1;
    fprintf(stderr, "[SHADER] preset '%s' (%s): %d passe(s), %d parametro(s), %d LUT(s)\n",
            pre->name, pre->file, pre->npass, pre->nparam, pre->nlut);
}

int ec_shader_chain_active(void)
{
    if (!s_resolved) sc_resolve();
    return s_active && !s_failed;
}

int ec_shader_chain_get_bplus(const char **model, const char **dedither,
                              double *intensity, int *enable)
{
    if (!ec_shader_chain_active() || !s_pre || !s_pre->has_bplus) return 0;
    if (model) *model = s_pre->bplus_model[0] ? s_pre->bplus_model : NULL;
    if (dedither) *dedither = s_pre->bplus_dedither[0] ? s_pre->bplus_dedither : NULL;
    if (intensity) *intensity = s_pre->bplus_intensity;
    if (enable) *enable = s_pre->bplus_enable;
    return 1;
}

/* PNG (LUTs) */
static uint8_t *sc_load_png(const char *path, int *out_w, int *out_h)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    uint8_t sig[8];
    if (fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8) != 0) { fclose(fp); return NULL; }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(fp); return NULL; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png, NULL, NULL); fclose(fp); return NULL; }
    uint8_t *volatile pixels = NULL;   /* volatile: modificados apos o setjmp */
    png_bytep *volatile rows = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(rows); free(pixels);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return NULL;
    }
    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);
    png_uint_32 w = png_get_image_width(png, info), h = png_get_image_height(png, info);
    int bit_depth = png_get_bit_depth(png, info), ct = png_get_color_type(png, info);
    if (w == 0 || h == 0 || w > 16384 || h > 16384) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return NULL;
    }
    if (bit_depth == 16) png_set_strip_16(png);
    if (ct == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ct == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (ct == PNG_COLOR_TYPE_RGB || ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    png_read_update_info(png, info);
    pixels = (uint8_t *)malloc((size_t)w * h * 4u);
    rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
    if (!pixels || !rows) {
        free(rows); free(pixels);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return NULL;
    }
    for (png_uint_32 y = 0; y < h; ++y) rows[y] = pixels + (size_t)y * w * 4u;
    png_read_image(png, rows);
    png_read_end(png, NULL);
    free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);
    *out_w = (int)w;
    *out_h = (int)h;
    return pixels;
}

static int sc_save_argb_png(const char *path, const uint32_t *argb, int w, int h)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(fp); return -1; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_write_struct(&png, NULL); fclose(fp); return -1; }
    uint8_t *row_rgb = (uint8_t *)malloc((size_t)w * 3u);
    if (!row_rgb || setjmp(png_jmpbuf(png))) {
        free(row_rgb);
        png_destroy_write_struct(&png, &info);
        fclose(fp);
        return -1;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (int y = 0; y < h; ++y) {
        const uint32_t *src = argb + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x) {
            uint32_t px = src[x];
            row_rgb[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row_rgb[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row_rgb[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        png_write_row(png, row_rgb);
    }
    png_write_end(png, NULL);
    free(row_rgb);
    png_destroy_write_struct(&png, &info);
    fclose(fp);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Calculo de dimensoes e viewport                                            */
/* ------------------------------------------------------------------------- */

static int sc_scale_dim(int type, float scale, int prev, int vp)
{
    double v;
    if (type == SC_SCALE_VIEWPORT) v = (double)scale * (double)vp;
    else if (type == SC_SCALE_ABSOLUTE) v = (double)scale;
    else v = (double)scale * (double)prev;
    if (!(v > 0.0)) v = 1.0;
    if (v > 16384.0) v = 16384.0;
    int r = (int)(v + 0.5);
    if (r < 1) r = 1;
    if (r > 16384) r = 16384;
    return r;
}

static void sc_compute_sizes(int src_w, int src_h, int vp_w, int vp_h)
{
    ScPreset *pre = s_pre;
    int pw = src_w, ph = src_h;
    for (int i = 0; i < pre->npass; ++i) {
        ScPass *ps = &pre->pass[i];
        int last = (i == pre->npass - 1);
        int tx = ps->type_x, ty = ps->type_y;
        float sx = ps->scale_x, sy = ps->scale_y;
        if (tx < 0) { tx = (last && !ps->has_scale_x) ? SC_SCALE_VIEWPORT : SC_SCALE_SOURCE; }
        if (ty < 0) { ty = (last && !ps->has_scale_y) ? SC_SCALE_VIEWPORT : SC_SCALE_SOURCE; }
        ps->out_w = sc_scale_dim(tx, sx, pw, vp_w);
        ps->out_h = sc_scale_dim(ty, sy, ph, vp_h);
        pw = ps->out_w;
        ph = ps->out_h;
    }
}

static void sc_compute_viewport(SDL_Renderer *renderer, int *vw, int *vh)
{
    int ow = 0, oh = 0, lw = 0, lh = 0;
    SDL_RendererLogicalPresentation lp_mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    SDL_GetRenderLogicalPresentation(renderer, &lw, &lh, &lp_mode);
    /* Diagnóstico/benchmark (S3.3): EC_SHADER_VIEWPORT=LxA simula um monitor de
     * LxA pixels (ex.: 3840x2160) — o fit do canvas lógico é calculado sobre ele e o
     * SDL redimensiona o resultado para a janela real. */
    {
        const char *ov = getenv("EC_SHADER_VIEWPORT");
        int fw = 0, fh = 0;
        if (ov && sscanf(ov, "%dx%d", &fw, &fh) == 2 && fw > 0 && fh > 0) {
            ow = fw;
            oh = fh;
        }
    }
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    if (lw > 0 && lh > 0) {
        double s = (double)ow / lw;
        double s2 = (double)oh / lh;
        if (s2 < s) s = s2;
        if (lp_mode == SDL_LOGICAL_PRESENTATION_INTEGER_SCALE && s >= 1.0) s = floor(s);
        *vw = (int)(lw * s + 0.5);
        *vh = (int)(lh * s + 0.5);
    } else {
        *vw = ow;
        *vh = oh;
    }
    if (*vw < 1) *vw = 1;
    if (*vh < 1) *vh = 1;
    if (*vw > 8192) *vw = 8192;
    if (*vh > 8192) *vh = 8192;
}

static void sc_disable(const char *why)
{
    if (!s_failed) fprintf(stderr, "[SHADER] cadeia desativada: %s\n", why);
    s_failed = 1;
}

/* ------------------------------------------------------------------------- */
/* SDL_gpu (.slangp -> DXIL / SPIR-V / MSL)                                   */
/* ------------------------------------------------------------------------- */

typedef struct {
    SDL_Renderer          *renderer;
    SDL_GPUDevice         *dev;
    SDL_GPUBuffer         *vbo;
    SDL_GPUSampler        *samplers[16];
    SDL_GPUTexture        *orig_tex;
    SDL_GPUTransferBuffer *orig_tb;
    int                    orig_w, orig_h;
    SDL_GPUTexture        *gpu_output;
    SDL_GPUTransferBuffer *dl_tb;
    int                    dl_w, dl_h;
    int                    ready;
} ScGpuState;

static ScGpuState s_gpu;

static const ScBuiltinShader *sc_gpu_find_builtin(const char *path)
{
    if (!path) return NULL;
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *base = (s1 > s2) ? (s1 + 1) : (s2 ? (s2 + 1) : path);
    for (size_t i = 0; i < k_sc_builtin_count; ++i) {
        if (_stricmp(base, k_sc_builtins[i].key) == 0)
            return &k_sc_builtins[i];
    }
    return NULL;
}

static SDL_GPUTextureFormat sc_gpu_pass_format(SDL_GPUDevice *dev, const ScPass *ps, int is_last)
{
    if (is_last)
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    if (ps->float_fb &&
        SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER))
        return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (ps->srgb_fb &&
        SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER))
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}

static SDL_GPUSampler *sc_gpu_get_sampler(SDL_GPUDevice *dev, int linear, int wrap)
{
    int idx = (linear ? 1 : 0) | ((wrap & 3) << 2);
    if (!s_gpu.samplers[idx]) {
        SDL_GPUSamplerCreateInfo ci;
        SDL_zero(ci);
        ci.min_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        ci.mag_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        ci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        SDL_GPUSamplerAddressMode am = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        if (wrap == SC_WRAP_REPEAT) am = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        else if (wrap == SC_WRAP_MIRROR) am = SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
        ci.address_mode_u = am;
        ci.address_mode_v = am;
        ci.address_mode_w = am;
        s_gpu.samplers[idx] = SDL_CreateGPUSampler(dev, &ci);
    }
    return s_gpu.samplers[idx];
}

static void sc_gpu_release(void)
{
    ScPreset *pre = s_pre;
    if (s_gpu.renderer)
        (void)SDL_FlushRenderer(s_gpu.renderer);
    if (s_gpu.dev)
        (void)SDL_WaitForGPUIdle(s_gpu.dev);
    if (s_output) {
        SDL_DestroyTexture(s_output);
        s_output = NULL;
    }
    if (s_gpu.dev) {
        if (pre) {
            for (int i = 0; i < pre->npass; ++i) {
                if (pre->pass[i].gpu_pipe) {
                    SDL_ReleaseGPUGraphicsPipeline(s_gpu.dev, pre->pass[i].gpu_pipe);
                    pre->pass[i].gpu_pipe = NULL;
                }
                if (pre->pass[i].gpu_out_tex) {
                    SDL_ReleaseGPUTexture(s_gpu.dev, pre->pass[i].gpu_out_tex);
                    pre->pass[i].gpu_out_tex = NULL;
                }
                pre->pass[i].gpu_cw = pre->pass[i].gpu_ch = pre->pass[i].gpu_cfmt = 0;
            }
            for (int l = 0; l < pre->nlut; ++l) {
                if (pre->lut_gpu_tex[l]) {
                    SDL_ReleaseGPUTexture(s_gpu.dev, pre->lut_gpu_tex[l]);
                    pre->lut_gpu_tex[l] = NULL;
                }
            }
        }
        for (int i = 0; i < 16; ++i) {
            if (s_gpu.samplers[i]) {
                SDL_ReleaseGPUSampler(s_gpu.dev, s_gpu.samplers[i]);
                s_gpu.samplers[i] = NULL;
            }
        }
        if (s_gpu.gpu_output) SDL_ReleaseGPUTexture(s_gpu.dev, s_gpu.gpu_output);
        if (s_gpu.orig_tex) SDL_ReleaseGPUTexture(s_gpu.dev, s_gpu.orig_tex);
        if (s_gpu.orig_tb) SDL_ReleaseGPUTransferBuffer(s_gpu.dev, s_gpu.orig_tb);
        if (s_gpu.dl_tb) SDL_ReleaseGPUTransferBuffer(s_gpu.dev, s_gpu.dl_tb);
        if (s_gpu.vbo) SDL_ReleaseGPUBuffer(s_gpu.dev, s_gpu.vbo);
    }
    memset(&s_gpu, 0, sizeof(s_gpu));
}

static int sc_gpu_init(SDL_Renderer *renderer)
{
    SDL_GPUDevice *dev = SDL_GetGPURendererDevice(renderer);
    if (!dev || !s_pre) return 0;

    SDL_GPUShaderFormat avail = SDL_GetGPUShaderFormats(dev);
    SDL_GPUShaderFormat fmt = 0;
    const char *fmt_name = NULL, *entry = NULL;
    if (avail & SDL_GPU_SHADERFORMAT_DXIL) {
        fmt = SDL_GPU_SHADERFORMAT_DXIL; fmt_name = "DXIL"; entry = "main";
    } else if (avail & SDL_GPU_SHADERFORMAT_SPIRV) {
        fmt = SDL_GPU_SHADERFORMAT_SPIRV; fmt_name = "SPIR-V"; entry = "main";
    } else if (avail & SDL_GPU_SHADERFORMAT_MSL) {
        fmt = SDL_GPU_SHADERFORMAT_MSL; fmt_name = "MSL"; entry = "main0";
    } else {
        fprintf(stderr, "[SHADER] SDL_gpu sem formato de shader compativel (0x%x)\n", (unsigned)avail);
        return 0;
    }

    s_gpu.renderer = renderer;
    s_gpu.dev = dev;
    ScPreset *pre = s_pre;

    /* VBO estatico com 4 vertices: float4 Position + float2 TexCoord */
    static const float k_quad[4][6] = {
        { 0.0f, 0.0f, 0.0f, 1.0f,  0.0f, 0.0f },
        { 1.0f, 0.0f, 0.0f, 1.0f,  1.0f, 0.0f },
        { 0.0f, 1.0f, 0.0f, 1.0f,  0.0f, 1.0f },
        { 1.0f, 1.0f, 0.0f, 1.0f,  1.0f, 1.0f },
    };
    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = (Uint32)sizeof(k_quad);
    s_gpu.vbo = SDL_CreateGPUBuffer(dev, &bci);
    if (!s_gpu.vbo) return 0;

    {
        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbci.size = (Uint32)sizeof(k_quad);
        SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &tbci);
        if (!tb) return 0;
        void *m = SDL_MapGPUTransferBuffer(dev, tb, false);
        if (!m) { SDL_ReleaseGPUTransferBuffer(dev, tb); return 0; }
        memcpy(m, k_quad, sizeof(k_quad));
        SDL_UnmapGPUTransferBuffer(dev, tb);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        if (!cmd) { SDL_ReleaseGPUTransferBuffer(dev, tb); return 0; }
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation src;
        SDL_GPUBufferRegion dst;
        SDL_zero(src); SDL_zero(dst);
        src.transfer_buffer = tb;
        dst.buffer = s_gpu.vbo;
        dst.size = (Uint32)sizeof(k_quad);
        SDL_UploadToGPUBuffer(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
        (void)SDL_SubmitGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(dev, tb);
    }

    for (int i = 0; i < pre->npass; ++i) {
        ScPass *ps = &pre->pass[i];
        const ScBuiltinShader *b = sc_gpu_find_builtin(ps->path);
        if (!b) {
            fprintf(stderr, "[SHADER] shader externo '%s' ainda nao pre-compilado para SDL_gpu; desativando cadeia\n",
                    ps->path);
            return 0;
        }
        ps->gpu_sh = b;

        const unsigned char *vcode = NULL, *fcode = NULL;
        size_t vsize = 0, fsize = 0;
        if (fmt == SDL_GPU_SHADERFORMAT_DXIL) {
            vcode = b->vs_dxil; vsize = b->vs_dxil_size;
            fcode = b->fs_dxil; fsize = b->fs_dxil_size;
        } else if (fmt == SDL_GPU_SHADERFORMAT_SPIRV) {
            vcode = b->vs_spv; vsize = b->vs_spv_size;
            fcode = b->fs_spv; fsize = b->fs_spv_size;
        } else {
            vcode = b->vs_msl; vsize = b->vs_msl_size;
            fcode = b->fs_msl; fsize = b->fs_msl_size;
        }
        if (!vcode || vsize <= 1u || !fcode || fsize <= 1u) {
            fprintf(stderr, "[SHADER] bytecode %s ausente para %s\n", fmt_name, b->key);
            return 0;
        }

        SDL_GPUShaderCreateInfo sci;
        SDL_zero(sci);
        sci.code = vcode; sci.code_size = vsize; sci.entrypoint = entry; sci.format = fmt;
        sci.stage = SDL_GPU_SHADERSTAGE_VERTEX;
        sci.num_uniform_buffers = b->vs_num_ubos;
        SDL_GPUShader *vsh = SDL_CreateGPUShader(dev, &sci);

        SDL_zero(sci);
        sci.code = fcode; sci.code_size = fsize; sci.entrypoint = entry; sci.format = fmt;
        sci.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        sci.num_samplers = b->fs_num_samplers;
        sci.num_uniform_buffers = b->fs_num_ubos;
        SDL_GPUShader *fsh = SDL_CreateGPUShader(dev, &sci);

        if (!vsh || !fsh) {
            fprintf(stderr, "[SHADER] SDL_CreateGPUShader falhou (%s): %s\n", b->key, SDL_GetError());
            if (vsh) SDL_ReleaseGPUShader(dev, vsh);
            if (fsh) SDL_ReleaseGPUShader(dev, fsh);
            return 0;
        }

        SDL_GPUVertexBufferDescription vbd;
        SDL_zero(vbd);
        vbd.slot = 0;
        vbd.pitch = 24u;
        vbd.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

        SDL_GPUVertexAttribute va[2];
        SDL_zero(va);
        va[0].location = 0; va[0].buffer_slot = 0; va[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; va[0].offset = 0u;
        va[1].location = 1; va[1].buffer_slot = 0; va[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2; va[1].offset = 16u;

        SDL_GPUColorTargetDescription ctd;
        SDL_zero(ctd);
        ctd.format = sc_gpu_pass_format(dev, ps, i == pre->npass - 1);

        SDL_GPUGraphicsPipelineCreateInfo pci;
        SDL_zero(pci);
        pci.vertex_shader = vsh;
        pci.fragment_shader = fsh;
        pci.vertex_input_state.vertex_buffer_descriptions = &vbd;
        pci.vertex_input_state.num_vertex_buffers = 1;
        pci.vertex_input_state.vertex_attributes = va;
        pci.vertex_input_state.num_vertex_attributes = 2;
        pci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        pci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pci.target_info.color_target_descriptions = &ctd;
        pci.target_info.num_color_targets = 1;

        ps->gpu_pipe = SDL_CreateGPUGraphicsPipeline(dev, &pci);
        SDL_ReleaseGPUShader(dev, vsh);
        SDL_ReleaseGPUShader(dev, fsh);
        if (!ps->gpu_pipe) {
            fprintf(stderr, "[SHADER] SDL_CreateGPUGraphicsPipeline falhou (%s): %s\n", b->key, SDL_GetError());
            return 0;
        }
    }

    for (int l = 0; l < pre->nlut; ++l) {
        int lw = 0, lh = 0;
        uint8_t *px = sc_load_png(pre->lut[l].path, &lw, &lh);
        if (!px) {
            fprintf(stderr, "[SHADER] LUT '%s': nao foi possivel ler %s\n", pre->lut[l].name, pre->lut[l].path);
            return 0;
        }
        SDL_GPUTextureCreateInfo tci;
        SDL_zero(tci);
        tci.type = SDL_GPU_TEXTURETYPE_2D;
        tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tci.width = (Uint32)lw;
        tci.height = (Uint32)lh;
        tci.layer_count_or_depth = 1u;
        tci.num_levels = 1u;
        tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &tci);

        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbci.size = (Uint32)((size_t)lw * (size_t)lh * 4u);
        SDL_GPUTransferBuffer *tb = tex ? SDL_CreateGPUTransferBuffer(dev, &tbci) : NULL;
        if (!tex || !tb) {
            free(px);
            if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
            if (tex) SDL_ReleaseGPUTexture(dev, tex);
            return 0;
        }
        void *m = SDL_MapGPUTransferBuffer(dev, tb, false);
        if (m) {
            memcpy(m, px, (size_t)lw * (size_t)lh * 4u);
            SDL_UnmapGPUTransferBuffer(dev, tb);
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
            if (cmd) {
                SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUTextureTransferInfo tti;
                SDL_GPUTextureRegion reg;
                SDL_zero(tti); SDL_zero(reg);
                tti.transfer_buffer = tb;
                tti.pixels_per_row = (Uint32)lw;
                tti.rows_per_layer = (Uint32)lh;
                reg.texture = tex;
                reg.w = (Uint32)lw; reg.h = (Uint32)lh; reg.d = 1u;
                SDL_UploadToGPUTexture(cp, &tti, &reg, false);
                SDL_EndGPUCopyPass(cp);
                (void)SDL_SubmitGPUCommandBuffer(cmd);
            }
        }
        SDL_ReleaseGPUTransferBuffer(dev, tb);
        free(px);
        pre->lut_gpu_tex[l] = tex;
        pre->lut_w[l] = lw;
        pre->lut_h[l] = lh;
    }

    const char *drv = SDL_GetGPUDeviceDriver(dev);
    fprintf(stderr, "[SHADER] SDL_gpu cadeia pronta: driver=%s fmt=%s preset=%s passes=%d\n",
            drv ? drv : "unknown", fmt_name, pre->name, pre->npass);
    return 1;
}

static int sc_gpu_ensure_pass_tex(ScPass *ps, SDL_GPUTextureFormat fmt)
{
    if (ps->gpu_out_tex && ps->gpu_cw == ps->out_w && ps->gpu_ch == ps->out_h && ps->gpu_cfmt == (int)fmt)
        return 1;
    if (ps->gpu_out_tex) {
        SDL_ReleaseGPUTexture(s_gpu.dev, ps->gpu_out_tex);
        ps->gpu_out_tex = NULL;
    }
    SDL_GPUTextureCreateInfo tci;
    SDL_zero(tci);
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = fmt;
    tci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = (Uint32)ps->out_w;
    tci.height = (Uint32)ps->out_h;
    tci.layer_count_or_depth = 1u;
    tci.num_levels = 1u;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    ps->gpu_out_tex = SDL_CreateGPUTexture(s_gpu.dev, &tci);
    if (!ps->gpu_out_tex) return 0;
    ps->gpu_cw = ps->out_w;
    ps->gpu_ch = ps->out_h;
    ps->gpu_cfmt = (int)fmt;
    return 1;
}

typedef struct {
    SDL_GPUTexture *tex;
    int w, h;
    int linear, wrap;
} ScGpuTexRef;

static int sc_gpu_resolve_tex(
    const ScPreset *pre, int pass_idx, const char *name,
    SDL_GPUTexture *src_tex, int src_w, int src_h,
    SDL_GPUTexture *orig_tex, int orig_w, int orig_h,
    ScGpuTexRef *out)
{
    const ScPass *ps = &pre->pass[pass_idx];
    out->linear = ps->linear;
    out->wrap = ps->wrap;

    if (strcmp(name, "Source") == 0) {
        out->tex = src_tex; out->w = src_w; out->h = src_h;
        return out->tex != NULL;
    }
    if (strcmp(name, "Original") == 0 || strcmp(name, "Orig") == 0) {
        out->tex = orig_tex; out->w = orig_w; out->h = orig_h;
        return out->tex != NULL;
    }
    if (strncmp(name, "PassPrev", 8) == 0) {
        int k = atoi(name + 8);
        int j = pass_idx - k;
        if (j >= 0 && j < pass_idx) {
            out->tex = pre->pass[j].gpu_out_tex;
            out->w = pre->pass[j].out_w;
            out->h = pre->pass[j].out_h;
            return out->tex != NULL;
        }
        if (j == -1) {
            out->tex = orig_tex; out->w = orig_w; out->h = orig_h;
            return out->tex != NULL;
        }
        return 0;
    }
    if (strncmp(name, "Pass", 4) == 0 && isdigit((unsigned char)name[4])) {
        int k = atoi(name + 4) - 1;
        if (k >= 0 && k < pass_idx) {
            out->tex = pre->pass[k].gpu_out_tex;
            out->w = pre->pass[k].out_w;
            out->h = pre->pass[k].out_h;
            return out->tex != NULL;
        }
        return 0;
    }
    for (int j = 0; j < pass_idx; ++j) {
        if (pre->pass[j].alias[0] && strcmp(pre->pass[j].alias, name) == 0) {
            out->tex = pre->pass[j].gpu_out_tex;
            out->w = pre->pass[j].out_w;
            out->h = pre->pass[j].out_h;
            return out->tex != NULL;
        }
    }
    for (int l = 0; l < pre->nlut; ++l) {
        if (strcmp(pre->lut[l].name, name) == 0) {
            out->tex = pre->lut_gpu_tex[l];
            out->w = pre->lut_w[l];
            out->h = pre->lut_h[l];
            out->linear = pre->lut[l].linear;
            out->wrap = pre->lut[l].wrap;
            return out->tex != NULL;
        }
    }
    return 0;
}

static void sc_gpu_fill_ubo(
    const ScPreset *pre, int pass_idx, const ScBuiltinUbo *ubo, uint8_t *buf,
    int src_w, int src_h, int orig_w, int orig_h, int ow, int oh)
{
    memset(buf, 0, ubo->size);
    const ScPass *ps = &pre->pass[pass_idx];

    for (uint16_t mi = 0; mi < ubo->nmembers; ++mi) {
        const ScBuiltinUboMember *m = &ubo->members[mi];
        if (m->offset >= ubo->size) continue;
        uint8_t *dst = buf + m->offset;

        if (strcmp(m->name, "MVP") == 0 && m->kind == 5u && m->offset + 64u <= ubo->size) {
            /* Column-major orthographic MVP mapping [0,1]x[0,1] top-down to SDL_gpu NDC [-1,1]x[1,-1] */
            static const float k_mvp[16] = {
                 2.0f,  0.0f, 0.0f, 0.0f,
                 0.0f, -2.0f, 0.0f, 0.0f,
                 0.0f,  0.0f, 1.0f, 0.0f,
                -1.0f,  1.0f, 0.0f, 1.0f
            };
            memcpy(dst, k_mvp, sizeof(k_mvp));
            continue;
        }
        if (strcmp(m->name, "FrameCount") == 0 && m->offset + 4u <= ubo->size) {
            uint32_t fc = s_frames;
            if (ps->frame_count_mod > 0) fc %= (uint32_t)ps->frame_count_mod;
            if (m->kind == 2u) {
                memcpy(dst, &fc, 4u);
            } else if (m->kind == 1u) {
                int32_t ifc = (int32_t)fc;
                memcpy(dst, &ifc, 4u);
            } else {
                float ffc = (float)fc;
                memcpy(dst, &ffc, 4u);
            }
            continue;
        }
        if (strcmp(m->name, "FrameDirection") == 0 && m->offset + 4u <= ubo->size) {
            int32_t fd = 1;
            if (m->kind == 0u) {
                float ffd = 1.0f;
                memcpy(dst, &ffd, 4u);
            } else {
                memcpy(dst, &fd, 4u);
            }
            continue;
        }
        if (m->kind == 4u && m->offset + 16u <= ubo->size) {
            int w = 0, h = 0;
            if (strcmp(m->name, "SourceSize") == 0) { w = src_w; h = src_h; }
            else if (strcmp(m->name, "OriginalSize") == 0 || strcmp(m->name, "OrigSize") == 0) { w = orig_w; h = orig_h; }
            else if (strcmp(m->name, "OutputSize") == 0) { w = ow; h = oh; }
            else if (strcmp(m->name, "FinalViewportSize") == 0) { w = s_vp_w; h = s_vp_h; }
            else {
                size_t nl = strlen(m->name);
                if (nl > 4u && strcmp(m->name + nl - 4u, "Size") == 0) {
                    char base_nm[96];
                    size_t bl = nl - 4u;
                    if (bl >= sizeof(base_nm)) bl = sizeof(base_nm) - 1u;
                    memcpy(base_nm, m->name, bl);
                    base_nm[bl] = '\0';
                    ScGpuTexRef tr;
                    if (sc_gpu_resolve_tex(pre, pass_idx, base_nm, NULL, src_w, src_h, NULL, orig_w, orig_h, &tr)) {
                        w = tr.w; h = tr.h;
                    } else if (strncmp(base_nm, "PassPrev", 8) == 0) {
                        int j = pass_idx - atoi(base_nm + 8);
                        if (j >= 0 && j < pass_idx) { w = pre->pass[j].out_w; h = pre->pass[j].out_h; }
                        else if (j == -1) { w = orig_w; h = orig_h; }
                    } else if (strncmp(base_nm, "Pass", 4) == 0 && isdigit((unsigned char)base_nm[4])) {
                        int k = atoi(base_nm + 4) - 1;
                        if (k >= 0 && k < pass_idx) { w = pre->pass[k].out_w; h = pre->pass[k].out_h; }
                    } else {
                        for (int j = 0; j < pass_idx; ++j) {
                            if (pre->pass[j].alias[0] && strcmp(pre->pass[j].alias, base_nm) == 0) {
                                w = pre->pass[j].out_w; h = pre->pass[j].out_h; break;
                            }
                        }
                        for (int l = 0; l < pre->nlut && w == 0; ++l) {
                            if (strcmp(pre->lut[l].name, base_nm) == 0) {
                                w = pre->lut_w[l]; h = pre->lut_h[l]; break;
                            }
                        }
                    }
                }
            }
            if (w > 0 && h > 0) {
                float v4[4] = { (float)w, (float)h, 1.0f / (float)w, 1.0f / (float)h };
                memcpy(dst, v4, 16u);
            }
            continue;
        }
        if (m->kind == 0u && m->offset + 4u <= ubo->size) {
            for (int k = 0; k < pre->nparam; ++k) {
                if (strcmp(pre->param[k].name, m->name) == 0) {
                    memcpy(dst, &pre->param[k].value, 4u);
                    break;
                }
            }
        }
    }
}

static void sc_gpu_maybe_capture(void)
{
    const char *cap = getenv("EC_SHADER_CAPTURE");
    if (!cap || !*cap || !s_gpu.gpu_output || s_out_w <= 0 || s_out_h <= 0) return;
    uint32_t target = 1u;
    const char *at = getenv("EC_SHADER_CAPTURE_AT");
    if (at && *at) {
        char *end = NULL;
        unsigned long v = strtoul(at, &end, 10);
        if (!end || *end) return;
        target = (uint32_t)v;
    }
    if (s_frames != target) return;

    if (!s_gpu.dl_tb || s_gpu.dl_w != s_out_w || s_gpu.dl_h != s_out_h) {
        if (s_gpu.dl_tb) SDL_ReleaseGPUTransferBuffer(s_gpu.dev, s_gpu.dl_tb);
        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        tbci.size = (Uint32)((size_t)s_out_w * (size_t)s_out_h * 4u);
        s_gpu.dl_tb = SDL_CreateGPUTransferBuffer(s_gpu.dev, &tbci);
        s_gpu.dl_w = s_out_w;
        s_gpu.dl_h = s_out_h;
    }
    if (!s_gpu.dl_tb) return;

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_gpu.dev);
    if (!cmd) return;
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_zero(src); SDL_zero(dst);
    src.texture = s_gpu.gpu_output;
    src.w = (Uint32)s_out_w; src.h = (Uint32)s_out_h; src.d = 1u;
    dst.transfer_buffer = s_gpu.dl_tb;
    dst.pixels_per_row = (Uint32)s_out_w;
    dst.rows_per_layer = (Uint32)s_out_h;
    SDL_DownloadFromGPUTexture(cp, &src, &dst);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return;
    if (SDL_WaitForGPUFences(s_gpu.dev, true, &fence, 1)) {
        const uint8_t *rgba = (const uint8_t *)SDL_MapGPUTransferBuffer(s_gpu.dev, s_gpu.dl_tb, false);
        uint32_t *argb = (uint32_t *)malloc((size_t)s_out_w * (size_t)s_out_h * sizeof(uint32_t));
        if (rgba && argb) {
            size_t n = (size_t)s_out_w * (size_t)s_out_h;
            for (size_t i = 0; i < n; ++i) {
                const uint8_t *px = rgba + i * 4u;
                argb[i] = ((uint32_t)px[3] << 24) | ((uint32_t)px[0] << 16) |
                          ((uint32_t)px[1] << 8) | (uint32_t)px[2];
            }
            if (sc_save_argb_png(cap, argb, s_out_w, s_out_h) == 0)
                fprintf(stderr, "[EC_SHADER_CAPTURE] frame=%u wrote %s (%dx%d)\n",
                        (unsigned)s_frames, cap, s_out_w, s_out_h);
        }
        free(argb);
        if (rgba) SDL_UnmapGPUTransferBuffer(s_gpu.dev, s_gpu.dl_tb);
    }
    SDL_ReleaseGPUFence(s_gpu.dev, fence);
}

static SDL_Texture *sc_gpu_process(
    SDL_Renderer *renderer, SDL_Texture *base_tex,
    const uint32_t *argb, int width, int height, int stride_px)
{
    ScPreset *pre = s_pre;
    if (!s_gpu.ready) {
        s_gpu.ready = 1;
        if (!sc_gpu_init(renderer)) {
            sc_gpu_release();
            sc_disable("falha ao inicializar cadeia SDL_gpu");
            return NULL;
        }
    }
    if (s_failed) return NULL;

    (void)SDL_FlushRenderer(renderer);

    int src_w = width, src_h = height;
    SDL_GPUTexture *base_gpu_tex = NULL;
    if (base_tex) {
        float ftw = 0.0f, fth = 0.0f;
        if (SDL_GetTextureSize(base_tex, &ftw, &fth) && ftw > 0.0f && fth > 0.0f) {
            base_gpu_tex = (SDL_GPUTexture *)SDL_GetPointerProperty(
                SDL_GetTextureProperties(base_tex),
                SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL);
            if (base_gpu_tex) {
                src_w = (int)ftw;
                src_h = (int)fth;
            }
        }
    }

    int vw = 0, vh = 0;
    sc_compute_viewport(renderer, &vw, &vh);
    s_vp_w = vw;
    s_vp_h = vh;
    sc_compute_sizes(src_w, src_h, vw, vh);
    int nlast = pre->npass - 1;
    int lw = pre->pass[nlast].out_w;
    int lh = pre->pass[nlast].out_h;

    if (!s_output || s_out_w != lw || s_out_h != lh) {
        if (s_output) { SDL_DestroyTexture(s_output); s_output = NULL; }
        if (s_gpu.gpu_output) { SDL_ReleaseGPUTexture(s_gpu.dev, s_gpu.gpu_output); s_gpu.gpu_output = NULL; }

        SDL_GPUTextureCreateInfo tci;
        SDL_zero(tci);
        tci.type = SDL_GPU_TEXTURETYPE_2D;
        tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tci.width = (Uint32)lw;
        tci.height = (Uint32)lh;
        tci.layer_count_or_depth = 1u;
        tci.num_levels = 1u;
        tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        s_gpu.gpu_output = SDL_CreateGPUTexture(s_gpu.dev, &tci);
        if (!s_gpu.gpu_output) { sc_disable("SDL_CreateGPUTexture(output) falhou"); return NULL; }

        SDL_PropertiesID props = SDL_CreateProperties();
        if (!props) { sc_disable("SDL_CreateProperties falhou"); return NULL; }
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, (Sint64)lw);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, (Sint64)lh);
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, s_gpu.gpu_output);
        s_output = SDL_CreateTextureWithProperties(renderer, props);
        SDL_DestroyProperties(props);
        if (!s_output) { sc_disable("SDL_CreateTextureWithProperties falhou"); return NULL; }
        SDL_SetTextureBlendMode(s_output, SDL_BLENDMODE_NONE);
        s_out_w = lw;
        s_out_h = lh;
    }
    SDL_SetTextureScaleMode(s_output, pre->pass[nlast].linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);

    if (!s_gpu.orig_tex || s_gpu.orig_w != width || s_gpu.orig_h != height) {
        if (s_gpu.orig_tex) SDL_ReleaseGPUTexture(s_gpu.dev, s_gpu.orig_tex);
        if (s_gpu.orig_tb) SDL_ReleaseGPUTransferBuffer(s_gpu.dev, s_gpu.orig_tb);

        SDL_GPUTextureCreateInfo tci;
        SDL_zero(tci);
        tci.type = SDL_GPU_TEXTURETYPE_2D;
        tci.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tci.width = (Uint32)width;
        tci.height = (Uint32)height;
        tci.layer_count_or_depth = 1u;
        tci.num_levels = 1u;
        tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        s_gpu.orig_tex = SDL_CreateGPUTexture(s_gpu.dev, &tci);

        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbci.size = (Uint32)((size_t)width * (size_t)height * 4u);
        s_gpu.orig_tb = SDL_CreateGPUTransferBuffer(s_gpu.dev, &tbci);
        if (!s_gpu.orig_tex || !s_gpu.orig_tb) { sc_disable("orig SDL_gpu alloc falhou"); return NULL; }
        s_gpu.orig_w = width;
        s_gpu.orig_h = height;
    }

    for (int i = 0; i < nlast; ++i) {
        ScPass *ps = &pre->pass[i];
        SDL_GPUTextureFormat pfmt = sc_gpu_pass_format(s_gpu.dev, ps, 0);
        if (!sc_gpu_ensure_pass_tex(ps, pfmt)) {
            sc_disable("falha ao alocar textura de passe SDL_gpu");
            return NULL;
        }
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_gpu.dev);
    if (!cmd) return NULL;

    /* Upload Original ARGB8888 (necessario se !base_gpu_tex ou se algum passe ler Original/Orig) */
    {
        uint8_t *dst_px = (uint8_t *)SDL_MapGPUTransferBuffer(s_gpu.dev, s_gpu.orig_tb, true);
        if (!dst_px) { (void)SDL_CancelGPUCommandBuffer(cmd); return NULL; }
        size_t row_bytes = (size_t)width * 4u;
        for (int y = 0; y < height; ++y)
            memcpy(dst_px + (size_t)y * row_bytes, argb + (size_t)y * (size_t)stride_px, row_bytes);
        SDL_UnmapGPUTransferBuffer(s_gpu.dev, s_gpu.orig_tb);

        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo tti;
        SDL_GPUTextureRegion reg;
        SDL_zero(tti); SDL_zero(reg);
        tti.transfer_buffer = s_gpu.orig_tb;
        tti.pixels_per_row = (Uint32)width;
        tti.rows_per_layer = (Uint32)height;
        reg.texture = s_gpu.orig_tex;
        reg.w = (Uint32)width; reg.h = (Uint32)height; reg.d = 1u;
        SDL_UploadToGPUTexture(cp, &tti, &reg, true);
        SDL_EndGPUCopyPass(cp);
    }

    SDL_GPUTexture *src0_tex = base_gpu_tex ? base_gpu_tex : s_gpu.orig_tex;
    uint8_t ubo_scratch[4096];

    for (int i = 0; i < pre->npass; ++i) {
        ScPass *ps = &pre->pass[i];
        const ScBuiltinShader *b = ps->gpu_sh;
        int is_last = (i == nlast);
        SDL_GPUTexture *target_tex = is_last ? s_gpu.gpu_output : ps->gpu_out_tex;
        SDL_GPUTexture *pass_src_tex = (i == 0) ? src0_tex : pre->pass[i - 1].gpu_out_tex;
        int pass_src_w = (i == 0) ? src_w : pre->pass[i - 1].out_w;
        int pass_src_h = (i == 0) ? src_h : pre->pass[i - 1].out_h;

        SDL_GPUColorTargetInfo cti;
        SDL_zero(cti);
        cti.texture = target_tex;
        cti.load_op = SDL_GPU_LOADOP_DONT_CARE;
        cti.store_op = SDL_GPU_STOREOP_STORE;
        cti.cycle = is_last ? true : false;

        SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, NULL);
        if (!rp) { (void)SDL_CancelGPUCommandBuffer(cmd); sc_disable("SDL_BeginGPURenderPass falhou"); return NULL; }

        SDL_GPUViewport vp;
        vp.x = 0.0f; vp.y = 0.0f;
        vp.w = (float)ps->out_w; vp.h = (float)ps->out_h;
        vp.min_depth = 0.0f; vp.max_depth = 1.0f;
        SDL_SetGPUViewport(rp, &vp);

        SDL_Rect sc;
        sc.x = 0; sc.y = 0; sc.w = ps->out_w; sc.h = ps->out_h;
        SDL_SetGPUScissor(rp, &sc);

        SDL_BindGPUGraphicsPipeline(rp, ps->gpu_pipe);
        SDL_GPUBufferBinding vbb;
        SDL_zero(vbb);
        vbb.buffer = s_gpu.vbo;
        SDL_BindGPUVertexBuffers(rp, 0, &vbb, 1);

        if (b->fs_num_samplers > 0u) {
            SDL_GPUTextureSamplerBinding smps[SC_MAX_UNITS];
            for (uint8_t si = 0; si < b->fs_num_samplers && si < SC_MAX_UNITS; ++si) {
                ScGpuTexRef tr;
                if (!sc_gpu_resolve_tex(pre, i, b->fs_samplers[si].name,
                                        pass_src_tex, pass_src_w, pass_src_h,
                                        s_gpu.orig_tex, width, height, &tr)) {
                    tr.tex = pass_src_tex; tr.w = pass_src_w; tr.h = pass_src_h;
                    tr.linear = ps->linear; tr.wrap = ps->wrap;
                }
                smps[si].texture = tr.tex;
                smps[si].sampler = sc_gpu_get_sampler(s_gpu.dev, tr.linear, tr.wrap);
            }
            SDL_BindGPUFragmentSamplers(rp, 0, smps, b->fs_num_samplers);
        }

        for (uint8_t ui = 0; ui < b->vs_num_ubos; ++ui) {
            const ScBuiltinUbo *u = &b->vs_ubos[ui];
            if (u->size <= sizeof(ubo_scratch)) {
                sc_gpu_fill_ubo(pre, i, u, ubo_scratch, pass_src_w, pass_src_h, width, height, ps->out_w, ps->out_h);
                SDL_PushGPUVertexUniformData(cmd, u->slot, ubo_scratch, u->size);
            }
        }
        for (uint8_t ui = 0; ui < b->fs_num_ubos; ++ui) {
            const ScBuiltinUbo *u = &b->fs_ubos[ui];
            if (u->size <= sizeof(ubo_scratch)) {
                sc_gpu_fill_ubo(pre, i, u, ubo_scratch, pass_src_w, pass_src_h, width, height, ps->out_w, ps->out_h);
                SDL_PushGPUFragmentUniformData(cmd, u->slot, ubo_scratch, u->size);
            }
        }

        SDL_DrawGPUPrimitives(rp, 4u, 1u, 0u, 0u);
        SDL_EndGPURenderPass(rp);
    }

    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        sc_disable("SDL_SubmitGPUCommandBuffer falhou");
        return NULL;
    }

    ++s_frames;
    sc_gpu_maybe_capture();
    return s_output;
}

SDL_Texture *ec_shader_chain_process(SDL_Renderer *renderer, SDL_Texture *base_tex,
                                     const uint32_t *argb, int width, int height, int stride_px)
{
    if (!ec_shader_chain_active() || !renderer || !argb || width <= 0 || height <= 0 || stride_px < width)
        return NULL;

    if (SDL_GetGPURendererDevice(renderer) == NULL) {
        sc_disable("requer renderer SDL_gpu");
        return NULL;
    }
    return sc_gpu_process(renderer, base_tex, argb, width, height, stride_px);
}

void ec_shader_chain_destroy(void)
{
    if (s_gpu.ready) {
        if (s_frames > 0 && s_pre)
            fprintf(stderr, "[SHADER] SDL_gpu preset=%s passes=%d frames=%u\n",
                    s_pre->name, s_pre->npass, (unsigned)s_frames);
        sc_gpu_release();
    }
    if (s_output) { SDL_DestroyTexture(s_output); s_output = NULL; }
    s_frames = 0;
    s_out_w = s_out_h = 0;
    s_failed = 0;
    sc_free_preset(s_pre);
    s_pre = NULL;
    s_resolved = 0;  /* proxima chamada reparseia (preset/params continuam configurados) */
    s_active = 0;
}

#else /* plataformas sem SDL_gpu: stubs */

void ec_shader_chain_set_preset_cli(const char *preset) { (void)preset; }
void ec_shader_chain_add_param_cli(const char *kv) { (void)kv; }
void ec_shader_chain_set_settings(const char *preset, const char *params) { (void)preset; (void)params; }
int ec_shader_chain_active(void) { return 0; }
int ec_shader_chain_get_bplus(const char **model, const char **dedither, double *intensity, int *enable)
{
    (void)model; (void)dedither; (void)intensity; (void)enable;
    return 0;
}
struct SDL_Texture *ec_shader_chain_process(struct SDL_Renderer *renderer, struct SDL_Texture *base_tex,
                                            const uint32_t *argb, int width, int height, int stride_px)
{
    (void)renderer; (void)base_tex; (void)argb; (void)width; (void)height; (void)stride_px;
    return NULL;
}
void ec_shader_chain_destroy(void) {}

#endif /* desktop SDL_gpu */
