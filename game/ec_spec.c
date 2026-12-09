/*
 * ec_spec.c — GameSpec de Eternal Champions (SEGA, 1993) USA NTSC.
 *
 * ROM: 3 MB (0x300000 bytes), CRC32 0x48F1A42E, GM MK-1145.
 * Vetores ($000000):
 *   Initial SSP = $01000000
 *   EntryPoint  = $00000200
 *   VBlank IRQ6 = $000006B6
 *   HBlank IRQ4 = NULL (confirmado inativo na Fase 1 §5.7; usa VDP Reg 11 H-scroll)
 */

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "audio.h"
#include "audio/mixer.h"
#include "ec_audio.h"
#include "ec_boss.h"
#include "ec_framegen.h"
#include "ec_hd.h"
#include "ec_hud_names.h"
#include "ec_pause.h"
#include "ec_shader_chain.h"
#include "ec_video.h"
#include "game_spec.h"
#include "genesis_runtime.h"
#include "input_map.h"
#include "m68k_interp.h"
#include "video/genesis_machine.h"

extern int      game_dispatch_table_size(void);
extern uint32_t game_dispatch_table_addr(int i);

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _MSC_VER
#include <strings.h>
#define _stricmp strcasecmp
#endif

static uint16_t spec_ram16(unsigned a)
{
    a &= 0xFFFFu;
    return (uint16_t)(((uint16_t)g_ram[a] << 8) | g_ram[(a + 1u) & 0xFFFFu]);
}

static uint32_t spec_ram32(unsigned a)
{
    a &= 0xFFFFu;
    return ((uint32_t)g_ram[a] << 24) |
           ((uint32_t)g_ram[(a + 1u) & 0xFFFFu] << 16) |
           ((uint32_t)g_ram[(a + 2u) & 0xFFFFu] << 8) |
           (uint32_t)g_ram[(a + 3u) & 0xFFFFu];
}

static int s_boot_init_done = 0;
static int s_diag_boss_sanctuary = 0;

/* Host-only audio remaster config state (never touches 68k/Z80/WRAM). */
static int      s_audio_mode_cli         = 0;
static int      s_audio_sf2_cli          = 0;
static int      s_audio_profiles_dir_cli = 0;
static int      s_audio_voices_cli       = 0;
static char     s_audio_voices_path[1024] = "";
static int      s_audio_bgm_vol_cli      = 0;
static int      s_audio_sfx_vol_cli      = 0;
static int      s_audio_blend_cli        = 0;
static int      s_audio_reverb_cli       = 0;
static char     s_audio_sf2_path[1024]   = "";
static char     s_audio_profiles_dir[1024] = "";
static uint16_t s_audio_last_pause_flag  = 0;

static char *ec_ini_trim(char *s)
{
    while (*s && isspace((unsigned char)*s))
        ++s;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
    return s;
}

static int ec_parse_double_strict(const char *val, double *out)
{
    if (!val || !*val || !out)
        return 0;
    char *end = NULL;
    double v = strtod(val, &end);
    if (end == val || *end != '\0' || !isfinite(v))
        return 0;
    *out = v;
    return 1;
}

/* Valor de settings.ini: remove aspas externas ou comentario final (" ;" / " #"). */
static char *ec_ini_clean_value(char *v)
{
    if (*v == '"') {
        ++v;
        char *q = strchr(v, '"');
        if (q)
            *q = 0;
        return v;
    }
    char *c = strstr(v, " ;");
    if (c)
        *c = 0;
    c = strstr(v, " #");
    if (c)
        *c = 0;
    return ec_ini_trim(v);
}

/* Valor numerico de flag --audio-*: sempre consome o valor; invalido -> aviso e ignora. */
static int ec_audio_cli_number(const char *key, const char *val, void (*setter)(float), int *cli_flag)
{
    double v = 0.0;
    if (!ec_parse_double_strict(val, &v)) {
        fprintf(stderr, "[EC-AUDIO] valor invalido para %s: '%s' (ignorado)\n", key, val);
        return 2;
    }
    setter((float)v);
    if (cli_flag)
        *cli_flag = 1;
    return 2;
}

/* Opcoes de aprimoramento ja definidas por CLI (o ini nao pode sobrepor CLI nem env). */
enum {
    EC_CLI_BPLUS_ENABLED = 1 << 0, EC_CLI_BPLUS_MODEL = 1 << 1, EC_CLI_BPLUS_BACKEND = 1 << 2,
    EC_CLI_BPLUS_DEDITHER = 1 << 3, EC_CLI_BPLUS_INTENSITY = 1 << 4, EC_CLI_BPLUS_BUDGET = 1 << 5,
    EC_CLI_HD_MANIFEST = 1 << 6, EC_CLI_HD_MODE = 1 << 7, EC_CLI_FRAMEGEN = 1 << 8,
    EC_CLI_HUD_NAMES = 1 << 9
};
static unsigned s_enh_cli_bits = 0;

static int ec_env_set(const char *name)
{
    const char *e = getenv(name);
    return e && *e;
}

static int ec_ini_parse_bool(const char *v, int *out)
{
    if (!_stricmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "on") || !_stricmp(v, "yes")) {
        *out = 1;
        return 1;
    }
    if (!_stricmp(v, "0") || !_stricmp(v, "false") || !_stricmp(v, "off") || !_stricmp(v, "no")) {
        *out = 0;
        return 1;
    }
    return 0;
}

/* Resolve um caminho relativo ao repo tentando "", "../", "../../" (exe em build/ ou build/x/). */
static void ec_resolve_repo_path(const char *rel, char *out, size_t cap)
{
    static const char *const k_prefix[] = { "", "../", "../../" };
    for (size_t i = 0; i < sizeof(k_prefix) / sizeof(k_prefix[0]); ++i) {
        snprintf(out, cap, "%s%s", k_prefix[i], rel);
        FILE *f = fopen(out, "rb");
        if (f) {
            fclose(f);
            return;
        }
    }
    snprintf(out, cap, "%s", rel);
}

static void ec_resolve_bplus_model_alias(const char *val, char *out, size_t cap)
{
    static const struct { const char *name; const char *file; } k_models[] = {
        { "v3_fast",     "assets/models/ec_bplus_v3_fast_weights.bin" },
        { "v3_hq",       "assets/models/ec_bplus_v3_hq_weights.bin" },
        { "v3_hq_janai", "assets/models/ec_bplus_v3_hq_janai_weights.bin" },
        { "v2",          "assets/models/ec_bplus_v2_flux_weights.bin" },
        { "v1",          "assets/models/ec_bplus_espcn4x_weights.bin" },
    };
    const char *rel = val;
    for (size_t i = 0; i < sizeof(k_models) / sizeof(k_models[0]); ++i) {
        if (!_stricmp(val, k_models[i].name)) {
            rel = k_models[i].file;
            break;
        }
    }
    if (rel != val) ec_resolve_repo_path(rel, out, cap);
    else snprintf(out, cap, "%s", val);
}

static void ec_resolve_hd_manifest_alias(const char *val, char *out, size_t cap)
{
    const char *rel = val;
    if (!_stricmp(val, "animesharp")) rel = "pipeline/manifest.json";
    else if (!_stricmp(val, "flux"))  rel = "pipeline/manifest_flux.json";
    if (rel != val) ec_resolve_repo_path(rel, out, cap);
    else snprintf(out, cap, "%s", val);
}

/* [ec.bplus] / [ec.hd] / [ec.game] do settings.ini. Precedencia CLI > env > ini. */
static void ec_ini_enhance_key(const char *section, const char *key, const char *val)
{
    double dv = 0.0;
    int b = 0;
    char path[1100];
    if (strcmp(section, "bplus") == 0) {
        if (strcmp(key, "enabled") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_ENABLED || ec_env_set("EC_NEURAL_BPLUS")) return;
            if (ec_ini_parse_bool(val, &b)) ec_video_enable_bplus(b);
            else fprintf(stderr, "[EC] settings.ini [ec.bplus] enabled invalido: '%s' (0|1)\n", val);
        } else if (strcmp(key, "model") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_MODEL || ec_env_set("EC_BPLUS_MODEL")) return;
            ec_resolve_bplus_model_alias(val, path, sizeof(path));
            ec_video_set_bplus_model(path);
        } else if (strcmp(key, "backend") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_BACKEND || ec_env_set("EC_BPLUS_BACKEND")) return;
            if (!strcmp(val, "auto") || !strcmp(val, "gpu") || !strcmp(val, "sdl_gpu") ||
                !strcmp(val, "cuda") || !strcmp(val, "gl")) ec_video_set_bplus_backend(val);
            else fprintf(stderr, "[EC] settings.ini [ec.bplus] backend invalido: '%s' (auto|gpu|cuda)\n", val);
        } else if (strcmp(key, "dedither") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_DEDITHER || ec_env_set("EC_BPLUS_DEDITHER")) return;
            if (!strcmp(val, "off") || !strcmp(val, "cbod") || !strcmp(val, "both")) ec_video_set_bplus_dedither(val);
            else fprintf(stderr, "[EC] settings.ini [ec.bplus] dedither invalido: '%s' (off|cbod|both)\n", val);
        } else if (strcmp(key, "intensity") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_INTENSITY || ec_env_set("EC_BPLUS_INTENSITY")) return;
            if (ec_parse_double_strict(val, &dv) && dv >= 0.0 && dv <= 4.0) ec_video_set_bplus_intensity(dv);
            else fprintf(stderr, "[EC] settings.ini [ec.bplus] intensity invalido: '%s' (0..4)\n", val);
        } else if (strcmp(key, "budget_ms") == 0) {
            if (s_enh_cli_bits & EC_CLI_BPLUS_BUDGET || ec_env_set("EC_BPLUS_BUDGET_MS")) return;
            if (ec_parse_double_strict(val, &dv) && dv >= 0.0) ec_video_set_bplus_budget_ms(dv);
            else fprintf(stderr, "[EC] settings.ini [ec.bplus] budget_ms invalido: '%s' (>= 0)\n", val);
        }
    } else if (strcmp(section, "hd") == 0) {
        if (strcmp(key, "manifest") == 0) {
            if (s_enh_cli_bits & EC_CLI_HD_MANIFEST || ec_env_set("EC_HD_MANIFEST")) return;
            ec_resolve_hd_manifest_alias(val, path, sizeof(path));
            if (ec_video_load_hd_manifest(path) < 0)
                fprintf(stderr, "[EC] settings.ini [ec.hd] manifest nao carregado: '%s'\n", path);
        } else if (strcmp(key, "mode") == 0) {
            if (s_enh_cli_bits & EC_CLI_HD_MODE || ec_env_set("EC_HD_MODE")) return;
            if (!ec_hd_set_mode_str(val))
                fprintf(stderr, "[EC] settings.ini [ec.hd] mode invalido: '%s' (off|planes|all)\n", val);
        }
    } else if (strcmp(section, "game") == 0) {
        if (strcmp(key, "unlock_boss") == 0) {
            if (ec_ini_parse_bool(val, &b)) {
                if (b) ec_boss_set_enabled(1);   /* CLI/env so ligam: ini = OR */
            } else {
                fprintf(stderr, "[EC] settings.ini [ec.game] unlock_boss invalido: '%s' (0|1)\n", val);
            }
        }
    }
}

/* Optional [ec.audio] / [ec.video] / [ec.bplus] / [ec.hd] / [ec.game] sections in runner settings.ini (CLI flags take precedence). */
static void ec_load_settings(const char *settings_path)
{
    if (!settings_path || !*settings_path)
        return;
    FILE *fp = fopen(settings_path, "r");
    if (!fp)
        return;

    int in_audio_section = 0;
    int in_video_section = 0;
    const char *enh_section = NULL;   /* "bplus" | "hd" | "game" */
    char ini_hd_manifest[1024] = {0};
    int ini_hd_mode_seen = 0;
    char line_buf[1280];
    while (fgets(line_buf, (int)sizeof(line_buf), fp) != NULL) {
        char *line = ec_ini_trim(line_buf);
        if (!*line || *line == ';' || *line == '#')
            continue;
        if (*line == '[') {
            in_audio_section = (strcmp(line, "[ec.audio]") == 0);
            in_video_section = (strcmp(line, "[ec.video]") == 0);
            enh_section = !strcmp(line, "[ec.bplus]") ? "bplus"
                        : !strcmp(line, "[ec.hd]") ? "hd"
                        : !strcmp(line, "[ec.game]") ? "game" : NULL;
            continue;
        }
        if (!in_audio_section && !in_video_section && !enh_section)
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = ec_ini_trim(line);
        char *val = ec_ini_trim(eq + 1);
        if (!*key || !*val)
            continue;

        if (enh_section) {
            char *ev = ec_ini_clean_value(val);
            if (*ev) {
                if (strcmp(enh_section, "hd") == 0 && strcmp(key, "manifest") == 0) {
                    snprintf(ini_hd_manifest, sizeof(ini_hd_manifest), "%s", ev);
                } else {
                    if (strcmp(enh_section, "hd") == 0 && strcmp(key, "mode") == 0)
                        ini_hd_mode_seen = 1;
                    ec_ini_enhance_key(enh_section, key, ev);
                }
            }
            continue;
        }

        if (in_video_section) {
            /* [ec.video]: shader_preset / shader_params (CLI e env vencem; ver ec_shader_chain.c) */
            char *cv = val;
            if (*cv == '"') {
                ++cv;
                char *q = strchr(cv, '"');
                if (q) *q = '\0';
            } else {
                char *c = strstr(cv, " ;");
                if (c) *c = '\0';
                c = strstr(cv, " #");
                if (c) *c = '\0';
                cv = ec_ini_trim(cv);
            }
            if (strcmp(key, "shader_preset") == 0)
                ec_shader_chain_set_settings(cv, NULL);
            else if (strcmp(key, "shader_params") == 0)
                ec_shader_chain_set_settings(NULL, cv);
            else if (strcmp(key, "framegen") == 0) {
                if (!(s_enh_cli_bits & EC_CLI_FRAMEGEN) && !ec_env_set("EC_FRAMEGEN")) {
                    if (!ec_framegen_set_mode_str_checked(cv))
                        fprintf(stderr, "[EC] settings.ini [ec.video] framegen invalido: '%s' (flow|vdp)\n", cv);
                }
            } else if (strcmp(key, "hud_names") == 0) {
                if (!(s_enh_cli_bits & EC_CLI_HUD_NAMES) && !ec_env_set("EC_HUD_NAMES")) {
                    int b = 0;
                    if (ec_ini_parse_bool(cv, &b))
                        ec_hud_names_set_enabled(b);
                    else
                        fprintf(stderr, "[EC] settings.ini [ec.video] hud_names invalido: '%s' (0|1)\n", cv);
                }
            }
            continue;
        }

        double dv = 0.0;
        val = ec_ini_clean_value(val);
        if (!*val)
            continue;
        if (strcmp(key, "remaster") == 0 && !s_audio_mode_cli) {
            (void)ec_audio_set_mode_str(val);
        } else if (strcmp(key, "sf2") == 0 && !s_audio_sf2_cli) {
            snprintf(s_audio_sf2_path, sizeof(s_audio_sf2_path), "%s", val);
        } else if (strcmp(key, "voices") == 0 && !s_audio_voices_cli) {
            snprintf(s_audio_voices_path, sizeof(s_audio_voices_path), "%s", val);
        } else if (strcmp(key, "profiles_dir") == 0 && !s_audio_profiles_dir_cli) {
            snprintf(s_audio_profiles_dir, sizeof(s_audio_profiles_dir), "%s", val);
        } else if (strcmp(key, "bgm_vol") == 0 && !s_audio_bgm_vol_cli && ec_parse_double_strict(val, &dv)) {
            ec_audio_set_bgm_vol((float)dv);
        } else if (strcmp(key, "sfx_vol") == 0 && !s_audio_sfx_vol_cli && ec_parse_double_strict(val, &dv)) {
            ec_audio_set_sfx_vol((float)dv);
        } else if (strcmp(key, "chip_blend") == 0 && !s_audio_blend_cli && ec_parse_double_strict(val, &dv)) {
            ec_audio_set_chip_blend((float)dv);
        } else if (strcmp(key, "dsp_reverb") == 0 && !s_audio_reverb_cli && ec_parse_double_strict(val, &dv)) {
            ec_audio_set_dsp_reverb((float)dv);
        } else if (strcmp(key, "hot_reload") == 0 && !ec_env_set("EC_AUDIO_HOT_RELOAD")) {
            int hb = 1;
            if (ec_ini_parse_bool(val, &hb))
                ec_audio_set_hot_reload(hb);
            else
                fprintf(stderr, "[EC-AUDIO] hot_reload invalido: '%s' (0|1)\n", val);
        }
    }
    fclose(fp);

    /* Align omitted [ec.hd] mode in settings.ini with launcher default ("off")
     * while preserving CLI --hd-manifest defaulting to all. */
    if (ini_hd_manifest[0]) {
        if (!ini_hd_mode_seen && !(s_enh_cli_bits & EC_CLI_HD_MODE) && !ec_env_set("EC_HD_MODE"))
            (void)ec_hd_set_mode_str("off");
        if (ec_hd_get_mode() != EC_HD_MODE_OFF)
            ec_ini_enhance_key("hd", "manifest", ini_hd_manifest);
    }
}

/* hybrid: mascara de audicao do chip (canais cujo instrumento esta no SF2 ficam mudos). */
static void ec_audio_mask_hook(int enabled, unsigned mask)
{
    audio_mixer_set_audition(enabled, mask);
}

static void ec_on_state_loaded(void)
{
    /* Clear host-side BGM/DSP playback buffers after savestate/rewind load. */
    ec_audio_on_state_loaded();
    ec_video_reset_ws_state();
    ec_pause_reset();
    s_audio_last_pause_flag = 0;
}

static void ec_on_post_reset(void)
{
    ec_boss_reset();
    ec_audio_reset();
    ec_video_reset_ws_state();
    ec_pause_reset();
    s_audio_last_pause_flag = 0;
    if (s_boot_init_done)
        return;
    s_boot_init_done = 1;

    g_input_map.p[0].pad_type = PAD_6BUTTON;
    g_input_map.p[1].pad_type = PAD_6BUTTON;
    machine_set_pad_type(0, 1);
    machine_set_pad_type(1, 1);

    const char *diag_boss = getenv("EC_DIAG_BOSS_SANCTUARY");
    s_diag_boss_sanctuary = (diag_boss && strcmp(diag_boss, "1") == 0);

    const char *unlock_boss = getenv("EC_UNLOCK_BOSS");
    if (unlock_boss && strcmp(unlock_boss, "1") == 0)
        ec_boss_set_enabled(1);

    /* Patches de ROM opt-in (clamp do Background + lista de nomes off-label). */
    ec_boss_apply_rom_patches();

    if (!(s_enh_cli_bits & EC_CLI_HD_MANIFEST)) {
        const char *manifest = getenv("EC_HD_MANIFEST");
        if (manifest && *manifest) {
            char mpath[1024];
            ec_resolve_hd_manifest_alias(manifest, mpath, sizeof(mpath));
            (void)ec_video_load_hd_manifest(mpath);
        }
    }
    if (!(s_enh_cli_bits & EC_CLI_BPLUS_MODEL)) {
        const char *env_bm = getenv("EC_BPLUS_MODEL");
        if (env_bm && *env_bm) {
            char mpath[1024];
            ec_resolve_bplus_model_alias(env_bm, mpath, sizeof(mpath));
            ec_video_set_bplus_model(mpath);
        }
    }

    /* Host-side audio remaster / studio DSP initialization (default: off). */
    ec_audio_init();

    if (!(s_enh_cli_bits & EC_CLI_FRAMEGEN)) {
        const char *env_fg = getenv("EC_FRAMEGEN");
        if (env_fg && *env_fg && !ec_framegen_set_mode_str_checked(env_fg))
            fprintf(stderr, "[EC] EC_FRAMEGEN invalido: '%s' (flow|vdp)\n", env_fg);
    }
    if (!(s_enh_cli_bits & EC_CLI_HUD_NAMES)) {
        const char *env_hn = getenv("EC_HUD_NAMES");
        if (env_hn && *env_hn) {
            int b = 0;
            if (ec_ini_parse_bool(env_hn, &b))
                ec_hud_names_set_enabled(b);
            else
                fprintf(stderr, "[EC] EC_HUD_NAMES invalido: '%s' (0|1)\n", env_hn);
        }
    }

    if (!s_audio_mode_cli) {
        const char *env_mode = getenv("EC_AUDIO_REMASTER");
        if (env_mode && *env_mode) {
            if (!ec_audio_set_mode_str(env_mode))
                fprintf(stderr, "[EC-AUDIO] EC_AUDIO_REMASTER invalido: '%s'\n", env_mode);
        }
    }
    if (!s_audio_sf2_cli) {
        const char *env_sf2 = getenv("EC_AUDIO_SF2");
        if (env_sf2 && *env_sf2)
            snprintf(s_audio_sf2_path, sizeof(s_audio_sf2_path), "%s", env_sf2);
    }
    if (!s_audio_voices_cli) {
        const char *env_voices = getenv("EC_AUDIO_VOICES");
        if (env_voices && *env_voices)
            snprintf(s_audio_voices_path, sizeof(s_audio_voices_path), "%s", env_voices);
    }
    if (!s_audio_profiles_dir_cli) {
        const char *env_profiles = getenv("EC_AUDIO_PROFILES_DIR");
        if (env_profiles && *env_profiles)
            snprintf(s_audio_profiles_dir, sizeof(s_audio_profiles_dir), "%s", env_profiles);
    }

    EcAudioMode audio_mode = ec_audio_get_mode();
    if (s_audio_sf2_path[0] != '\0') {
        if (!ec_audio_load_soundfont(s_audio_sf2_path))
            fprintf(stderr, "[EC-AUDIO] aviso: falha ao carregar SoundFont '%s' (degradando para DSP)\n",
                    s_audio_sf2_path);
    } else if (audio_mode == EC_AUDIO_MODE_HYBRID || audio_mode == EC_AUDIO_MODE_OST) {
        static const char *const k_default_sf2s[] = {
            "assets/soundfonts/TimGM6mb.sf2",
            "../assets/soundfonts/TimGM6mb.sf2"
        };
        int loaded = 0;
        for (size_t i = 0; i < sizeof(k_default_sf2s) / sizeof(k_default_sf2s[0]); ++i) {
            if (ec_audio_load_soundfont(k_default_sf2s[i])) {
                loaded = 1;
                break;
            }
        }
        if (!loaded)
            fprintf(stderr, "[EC-AUDIO] aviso: SoundFont default nao encontrado (degradando para DSP)\n");
    }

    /* voices.toml explicito (CLI > settings.ini > env); senao o motor procura
     * <profiles_dir>/../voices.toml ao carregar os perfis. */
    if (s_audio_voices_path[0] != '\0') {
        if (ec_audio_load_voices(s_audio_voices_path) < 0)
            fprintf(stderr, "[EC-AUDIO] aviso: falha ao carregar voices '%s'\n", s_audio_voices_path);
    }

    if (s_audio_profiles_dir[0] != '\0') {
        if (ec_audio_load_profiles_dir(s_audio_profiles_dir) < 0)
            fprintf(stderr, "[EC-AUDIO] aviso: falha ao carregar perfis '%s'\n", s_audio_profiles_dir);
    } else if (audio_mode == EC_AUDIO_MODE_HYBRID || audio_mode == EC_AUDIO_MODE_OST) {
        static const char *const k_default_profile_dirs[] = {
            "assets/audio_remaster/profiles",
            "../assets/audio_remaster/profiles"
        };
        for (size_t i = 0; i < sizeof(k_default_profile_dirs) / sizeof(k_default_profile_dirs[0]); ++i) {
            if (ec_audio_load_profiles_dir(k_default_profile_dirs[i]) >= 0)
                break;
        }
    }

    ec_audio_set_chip_mask_hook(ec_audio_mask_hook);
    audio_mixer_set_chip_observer(ec_audio_on_chip_write);
    audio_set_extra_source(ec_audio_mix_callback);
}

static void ec_call_entry_point(void)
{
    ec_on_post_reset();
    recomp_call_addr(0x000200u);
}

static void ec_call_vblank(void)
{
    ec_boss_vblank();

    /* Passive safety net on State_ChangedFlag ($FFFFFD68): 0x0080 = Main_PauseLoop.
     * Resume is driven by Sound_Cmd0D ($00092E) because Main_PauseLoop restores
     * $FD68 to $FFFF while still paused before checking Start. */
    uint16_t pause_flag = spec_ram16(0xFD68u);
    if (pause_flag == 0x0080u && s_audio_last_pause_flag != 0x0080u)
        ec_audio_on_bgm_pause(1);
    s_audio_last_pause_flag = pause_flag;

    if (s_diag_boss_sanctuary) {
        uint16_t st = spec_ram16(0xFD64u);
        if (st == 18u) {
            s_diag_boss_sanctuary = 0;
        } else if (st == 1u && g_ram[0x978Au] == 9u) {
            static int fired = 0;
            static uint32_t first_frame = 0;
            uint32_t fr = (uint32_t)((uint32_t)g_ram[0xFD72u] << 24 |
                                     (uint32_t)g_ram[0xFD73u] << 16 |
                                     (uint32_t)g_ram[0xFD74u] << 8 |
                                     (uint32_t)g_ram[0xFD75u]);
            if (fired == 0) first_frame = fr;
            fired++;
            if (fired == 1)
                fprintf(stderr, "[BOSS-HOOK] first fire frame=$%08X st=%d 978A=%02X\n", first_frame, (int)st, g_ram[0x978Au]);
            g_ram[0x9782u] = 9u;
            g_ram[0x9CBCu] = 0u;
            g_ram[0x9CBDu] = 9u;
        }
    }
    recomp_call_addr(0x0006B6u);
}

/*
 * Purely passive 68k->Z80 sound-command observer + boss hook dispatcher.
 * Audio hook PCs NEVER mutate g_cpu, g_ram, or g_machine and ALWAYS return 0.
 *
 * Confirmed against disasm/code/sound_cmd.asm and disasm/code/menu_system.asm:
 *   $0008B8 (Sound_PlayBootSend, link a4,#0): reached from $0008A8/$0008B0
 *     after $9388/$9386 guards; 4(a7) holds uint32_t id (0x00..0x0B = Bank 1
 *     BGM; >=0x18 = SFX/voices ignored so BGM keeps playing).
 *   $000A28 (Sound_PlaySong2, link a4,#0): 4(a7) holds Bank 2 song id
 *     (0x00..0x04), mapped to unified Sound Test ID 0x0C + id (12..16).
 *   $000920 (Sound_Cmd0C): pause.
 *   $00092E (Sound_Cmd0D): resume.
 *   $00093C (Sound_Cmd16): stop / fade.
 */
static int ec_instruction_hook(uint32_t pc)
{
    switch (pc) {
    case 0x0008B8u: {
        uint32_t sp = g_cpu.A[7] & 0xFFFFFFu;
        if (sp >= 0xFF0000u && sp + 8u <= 0x1000000u) {
            uint32_t raw_id = spec_ram32(sp + 4u) & 0xFFu;
            if (raw_id <= 0x0Bu)
                ec_audio_on_bgm_play(raw_id);
        }
        return 0;
    }
    case 0x000A28u: {
        uint32_t sp = g_cpu.A[7] & 0xFFFFFFu;
        if (sp >= 0xFF0000u && sp + 8u <= 0x1000000u) {
            uint32_t raw_id = spec_ram32(sp + 4u) & 0xFFu;
            ec_audio_on_bgm_play(0x0Cu + raw_id);
        }
        return 0;
    }
    case 0x000920u:
        ec_audio_on_bgm_pause(1);
        return 0;
    case 0x00092Eu:
        ec_audio_on_bgm_pause(0);
        return 0;
    case 0x00093Cu:
        ec_audio_on_bgm_stop(1);
        return 0;
    case 0x00E684u:
    case 0x00E6CEu:
    case 0x00E7B0u:
        ec_video_on_sprite_hook(pc); /* passivo: sub-sprites descartados e objetos presos a camada */
        return 0;
    default:
        break;
    }
    ec_pause_instruction_hook(pc);
    return ec_boss_instruction_hook(pc);
}

static int ec_handle_arg(const char *key, const char *val)
{
    if (!key)
        return 0;
    if (strcmp(key, "--neural-bplus") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_ENABLED;
    else if (strcmp(key, "--bplus-model") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_MODEL | EC_CLI_BPLUS_ENABLED;
    else if (strcmp(key, "--bplus-backend") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_BACKEND;
    else if (strcmp(key, "--bplus-dedither") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_DEDITHER;
    else if (strcmp(key, "--bplus-intensity") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_INTENSITY;
    else if (strcmp(key, "--bplus-budget-ms") == 0) s_enh_cli_bits |= EC_CLI_BPLUS_BUDGET;
    else if (strcmp(key, "--hd-manifest") == 0) s_enh_cli_bits |= EC_CLI_HD_MANIFEST;
    else if (strcmp(key, "--hd-mode") == 0) s_enh_cli_bits |= EC_CLI_HD_MODE;
    if (strcmp(key, "--hd-manifest") == 0 && val && *val) {
        char path[1024];
        ec_resolve_hd_manifest_alias(val, path, sizeof(path));
        (void)ec_video_load_hd_manifest(path);
        return 2;
    }
    if (strcmp(key, "--hd-mode") == 0 && val && *val) {
        if (ec_hd_set_mode_str(val))
            return 2;
    }
    if (strcmp(key, "--neural-bplus") == 0) {
        ec_video_enable_bplus(1);
        return 1;
    }
    if (strcmp(key, "--unlock-boss") == 0) {
        ec_boss_set_enabled(1);
        return 1;
    }
    if (strcmp(key, "--bplus-model") == 0 && val && *val) {
        char path[1024];
        ec_resolve_bplus_model_alias(val, path, sizeof(path));
        ec_video_set_bplus_model(path);
        ec_video_enable_bplus(1);
        return 2;
    }
    if (strcmp(key, "--bplus-budget-ms") == 0 && val && *val) {
        double v = 0.0;
        if (ec_parse_double_strict(val, &v) && v >= 0.0) {
            ec_video_set_bplus_budget_ms(v);
            return 2;
        }
    }
    if (strcmp(key, "--bplus-intensity") == 0 && val && *val) {
        double v = 0.0;
        if (ec_parse_double_strict(val, &v) && v >= 0.0) {
            ec_video_set_bplus_intensity(v);
            return 2;
        }
    }
    if (strcmp(key, "--bplus-backend") == 0 && val && *val) {
        ec_video_set_bplus_backend(val);
        return 2;
    }
    if (strcmp(key, "--bplus-dedither") == 0 && val && *val) {
        ec_video_set_bplus_dedither(val);
        return 2;
    }
    if (strcmp(key, "--shader-preset") == 0 && val && *val) {
        ec_shader_chain_set_preset_cli(val);
        return 2;
    }
    if (strcmp(key, "--shader-param") == 0 && val && *val) {
        ec_shader_chain_add_param_cli(val);
        return 2;
    }
    if (strcmp(key, "--framegen") == 0 && val && *val) {
        if (ec_framegen_set_mode_str_checked(val)) {
            s_enh_cli_bits |= EC_CLI_FRAMEGEN;
            return 2;
        }
        fprintf(stderr, "[EC] --framegen invalido: '%s' (flow|vdp)\n", val);
        return 2;
    }
    if (strcmp(key, "--hud-names") == 0) {
        ec_hud_names_set_enabled(1);
        s_enh_cli_bits |= EC_CLI_HUD_NAMES;
        return 1;
    }
    if (strcmp(key, "--no-hud-names") == 0) {
        ec_hud_names_set_enabled(0);
        s_enh_cli_bits |= EC_CLI_HUD_NAMES;
        return 1;
    }
    if (strcmp(key, "--audio-remaster") == 0 && val && *val) {
        if (ec_audio_set_mode_str(val)) {
            s_audio_mode_cli = 1;
        } else {
            fprintf(stderr, "[EC-AUDIO] --audio-remaster invalido: '%s' (use off|dsp|hybrid|ost)\n", val);
        }
        return 2;
    }
    if (strcmp(key, "--audio-sf2") == 0 && val && *val) {
        snprintf(s_audio_sf2_path, sizeof(s_audio_sf2_path), "%s", val);
        s_audio_sf2_cli = 1;
        return 2;
    }
    if (strcmp(key, "--audio-voices") == 0 && val && *val) {
        snprintf(s_audio_voices_path, sizeof(s_audio_voices_path), "%s", val);
        s_audio_voices_cli = 1;
        return 2;
    }
    if (strcmp(key, "--audio-profiles-dir") == 0 && val && *val) {
        snprintf(s_audio_profiles_dir, sizeof(s_audio_profiles_dir), "%s", val);
        s_audio_profiles_dir_cli = 1;
        return 2;
    }
    if (strcmp(key, "--audio-manifest") == 0 && val && *val) {
        fprintf(stderr, "[EC-AUDIO] aviso: --audio-manifest obsoleto; o modulo usa sintese em tempo real (--audio-sf2 + --audio-profiles-dir)\n");
        return 2;
    }
    if (strcmp(key, "--audio-bgm-vol") == 0 && val && *val)
        return ec_audio_cli_number(key, val, ec_audio_set_bgm_vol, &s_audio_bgm_vol_cli);
    if (strcmp(key, "--audio-sfx-vol") == 0 && val && *val)
        return ec_audio_cli_number(key, val, ec_audio_set_sfx_vol, &s_audio_sfx_vol_cli);
    if (strcmp(key, "--audio-chip-blend") == 0 && val && *val)
        return ec_audio_cli_number(key, val, ec_audio_set_chip_blend_override, &s_audio_blend_cli);
    if (strcmp(key, "--audio-dsp-reverb") == 0 && val && *val)
        return ec_audio_cli_number(key, val, ec_audio_set_dsp_reverb, &s_audio_reverb_cli);
    return 0;
}

static uint32_t ec_save_resume_pc(uint8_t game_mode)
{
    (void)game_mode;
    return 0x00255Eu; /* Main_OuterLoop */
}

static int ec_is_native_entry(uint32_t addr)
{
    int lo = 0;
    int hi = game_dispatch_table_size();
    addr &= 0xFFFFFFu;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        uint32_t entry = game_dispatch_table_addr(mid);
        if (entry < addr)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < game_dispatch_table_size() && game_dispatch_table_addr(lo) == addr;
}

static void ec_release_z80_bus_if_locked(void)
{
    if (spec_ram16(0xFD6Au) != 0u || g_machine.bus.z80_busreq != 0u) {
        g_ram[0xFD6Au] = 0u;
        g_ram[0xFD6Bu] = 0u;
        m68k_write16(0x00A11100u, 0u);
    }
}

static uint32_t ec_unwind_to_clean_pc(void)
{
    uint32_t sp = g_cpu.A[7] & 0xFFFFFFu;
    if (sp >= 0xFF0000u && sp < 0x1000000u && !(sp & 1u)) {
        /* Priority 1: saved inside Main_FrameLoop ($00FD24); unwind movem + return to caller tail. */
        static const uint32_t k_ml_rets[] = {
            0x00FCEEu, /* Frame_RunN after bsr Main_FrameLoop */
            0x00FD08u, /* Frame_WaitKey after bsr Main_FrameLoop */
            0x00FE34u, /* FrameRun loop after bsr Main_FrameLoop */
            0x00FE4Au, /* FrameRun tail after bsr Main_FrameLoop */
        };
        for (uint32_t a = sp; a + 4u <= 0x1000000u; a += 2u) {
            uint32_t ret = spec_ram32(a) & 0xFFFFFFu;
            int matched = 0;
            for (size_t i = 0; i < sizeof(k_ml_rets) / sizeof(k_ml_rets[0]); ++i) {
                if (ret == k_ml_rets[i]) {
                    matched = 1;
                    break;
                }
            }
            if (matched && a >= 0xFF003Cu && spec_ram32(a - 4u) == 0x00C00000u) {
                for (unsigned i = 0; i < 8u; ++i)
                    g_cpu.D[i] = spec_ram32(a - 60u + i * 4u);
                for (unsigned i = 0; i < 7u; ++i)
                    g_cpu.A[i] = spec_ram32(a - 28u + i * 4u);
                g_cpu.A[7] = a + 4u;
                g_cpu.SR = (uint16_t)((g_cpu.SR & ~0x0700u) | 0x2000u);
                ec_release_z80_bus_if_locked();
                return ret;
            }
        }

        /* Priority 2: saved inside VBlank_WaitFrames ($00CB42). */
        if (sp + 4u <= 0x1000000u) {
            static const uint32_t k_vbl_rets[] = {
                0x00FCEAu, /* Frame_RunN after jsr VBlank_WaitFrames */
                0x00FD04u, /* Frame_WaitKey after jsr VBlank_WaitFrames */
                0x00FE2Eu, /* FrameRun loop after jsr VBlank_WaitFrames */
                0x00FE44u, /* FrameRun after jsr VBlank_WaitFrames */
                0x00FE52u, /* FrameRun tail after jsr VBlank_WaitFrames */
            };
            uint32_t top = spec_ram32(sp) & 0xFFFFFFu;
            for (size_t i = 0; i < sizeof(k_vbl_rets) / sizeof(k_vbl_rets[0]); ++i) {
                if (top == k_vbl_rets[i]) {
                    g_ram[0xFD76u] = 0u;
                    g_ram[0xFD77u] = 0u;
                    g_cpu.A[7] = sp + 4u;
                    g_cpu.SR = (uint16_t)((g_cpu.SR & ~0x0700u) | 0x2000u);
                    ec_release_z80_bus_if_locked();
                    return top;
                }
            }
        }

        /* Priority 3: saved mid-state-init/decompression under State_SetState ($00FE74). */
        for (uint32_t a = sp; a + 8u <= 0x1000000u; a += 2u) {
            if ((spec_ram32(a) & 0xFFFFFFu) == 0x0024ECu &&
                (spec_ram32(a + 4u) & 0xFFFFFFu) == 0x002306u) {
                g_cpu.A[7] = a;
                g_cpu.A[6] = 0x00C00000u;
                g_cpu.D[0] = spec_ram16(0xFD64u);
                g_cpu.SR = 0x2000u;
                ec_release_z80_bus_if_locked();
                return 0x00FE74u; /* State_SetState */
            }
        }
    }

    /* Priority 4: cold boot fallback (pre-Sub_246E early boot snapshot). */
    g_cpu.A[7] = 0x01000000u;
    g_cpu.A[6] = 0x00C00000u;
    g_cpu.SR = 0x2700u;
    ec_release_z80_bus_if_locked();
    return 0x002230u; /* Main_Entry */
}

static void ec_call_resume(uint32_t resume_pc)
{
    (void)resume_pc;
    g_cpu.PC = ec_unwind_to_clean_pc() & 0xFFFFFFu;
    g_rte_pending = 0;
    g_split_sp_popped = 0;
    fprintf(stderr, "[EC-RESUME] unwound -> PC=$%06X A7=$%08X A6=$%08X SR=$%04X st=%u\n",
            g_cpu.PC, g_cpu.A[7], g_cpu.A[6], g_cpu.SR, (unsigned)spec_ram16(0xFD64u));

    for (;;) {
        uint32_t pc = g_cpu.PC & 0xFFFFFFu;
        if (ec_is_native_entry(pc)) {
            uint32_t pre_sp = g_cpu.A[7];
            g_rte_pending = 0;
            g_split_sp_popped = 0;
            recomp_call_addr(pc);
            g_rte_pending = 0;
            g_split_sp_popped = 0;
            if (g_cpu.A[7] == pre_sp) {
                uint32_t sp = g_cpu.A[7] & 0xFFFFFFu;
                if (sp >= 0xFF0000u && sp + 4u <= 0x1000000u) {
                    g_cpu.PC = m68k_read32(g_cpu.A[7]) & 0xFFFFFFu;
                    g_cpu.A[7] += 4u;
                } else {
                    break;
                }
            }
            continue;
        }
        M68kiStatus st = m68k_interp_step();
        if (st != M68KI_OK) {
            fprintf(stderr, "[EC-RESUME] interp halt st=%d PC=$%06X op=$%04X A7=$%08X\n",
                    (int)st, g_m68ki_bad_pc, g_m68ki_bad_op, g_cpu.A[7]);
            break;
        }
    }
}

static void ec_fill_frame_record(uint8_t game_data[256])
{
    uint16_t state   = spec_ram16(0xFD64u); /* State_Current */
    uint16_t timer   = spec_ram16(0x9CB4u); /* Fight_RoundTimer */
    uint16_t p1_hp   = spec_ram16(0xAB86u + 0x68u);
    uint16_t p2_hp   = spec_ram16(0xAA52u + 0x68u);
    uint16_t p1_x    = spec_ram16(0xAB86u + 0x42u);
    uint16_t p1_y    = spec_ram16(0xAB86u + 0x46u);
    uint16_t p2_x    = spec_ram16(0xAA52u + 0x42u);
    uint16_t p2_y    = spec_ram16(0xAA52u + 0x46u);

    uint16_t fields[8] = {state, timer, p1_hp, p2_hp, p1_x, p1_y, p2_x, p2_y};
    for (size_t i = 0; i < 8; ++i) {
        game_data[i * 2 + 0] = (uint8_t)(fields[i] >> 8);
        game_data[i * 2 + 1] = (uint8_t)(fields[i] & 0xFFu);
    }
}

const GameSpec g_game_spec = {
    .video                 = &g_ec_video,
    .video_default         = "off",
    .load_settings         = ec_load_settings,
    .display_name          = "Eternal Champions",
    .short_name            = "EC",
    .expected_rom_crc32    = 0x48F1A42Eu,
    .expected_rom_size     = 0x300000u,
    .tier3_floor_default   = 1,
    .call_entry_point      = ec_call_entry_point,
    .dispatch_main_loop_pc = 0x000255Eu, /* Main_OuterLoop: re-enter when the
                                            loop unwinds (file-load resumes
                                            lack the boot chain's tail
                                            frames; the win-sequence rts must
                                            land somewhere that loops) */
    .save_resume_pc        = ec_save_resume_pc,
    .call_resume           = ec_call_resume,
    .call_vblank           = ec_call_vblank,
    .call_hblank           = NULL,
    .on_post_reset         = ec_on_post_reset,
    .on_state_loaded       = ec_on_state_loaded,
    .handle_arg            = ec_handle_arg,
    .arg_usage             = "--hd-manifest <animesharp|flux|path> | --hd-mode <off|planes|all> | --neural-bplus | --bplus-model <v3_fast|v3_hq|v3_hq_janai|v2|v1|path> | --bplus-backend <auto|gpu|cuda> | --bplus-budget-ms <ms> | --bplus-intensity <f> | --bplus-dedither <off|cbod|both> | --shader-preset <off|nome|caminho.slangp> | --shader-param <NOME=valor> | --framegen <flow|vdp> | --hud-names | --no-hud-names | --unlock-boss | --audio-remaster <off|dsp|hybrid|ost> | --audio-sf2 <path> | --audio-profiles-dir <dir> | --audio-bgm-vol <f> | --audio-sfx-vol <f> | --audio-chip-blend <f> | --audio-dsp-reverb <f>",
    .instruction_hook      = ec_instruction_hook,
    .rb_state_save         = ec_boss_rb_state_save,
    .rb_state_load         = ec_boss_rb_state_load,
    .fill_frame_record     = ec_fill_frame_record,
    .frame_record_version  = 1u,
};
