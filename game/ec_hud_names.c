/*
 * ec_hud_names.c — Host-only fighter name overlay below P1/P2 health bars.
 *
 * Strictly opt-in and 100% read-only on WRAM/VDP registers/CRAM so 68000/Z80
 * simulation, netplay digests, and deterministic harness parity stay intact.
 */

#include "ec_hud_names.h"
#include "ec_boss.h"
#include "genesis_runtime.h"
#include "genesis_vdp.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define HUD_TEXT_Y0      23
#define HUD_TEXT_H       7
#define HUD_P1_X         30
#define HUD_P2_RIGHT_X   292
#define HUD_GLYPH_W      5
#define HUD_GLYPH_STEP   6

static int s_enabled = 0;

void ec_hud_names_set_enabled(int enabled)
{
    s_enabled = enabled ? 1 : 0;
}

int ec_hud_names_is_enabled(void)
{
    return s_enabled;
}

static uint16_t hud_ram16(const uint8_t *wram, uint32_t addr)
{
    uint32_t a = addr & 0xFFFFu;
    return (uint16_t)(((uint16_t)wram[a] << 8) | wram[(a + 1u) & 0xFFFFu]);
}

static const uint8_t *hud_glyph(char ch)
{
    static const uint8_t k_blank[7]  = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t k_dash[7]   = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static const uint8_t k_colon[7]  = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
    static const uint8_t k_digits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 */
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 */
        {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, /* 2 */
        {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}, /* 3 */
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 */
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 */
        {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* 6 */
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 */
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 */
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E}, /* 9 */
    };
    static const uint8_t k_alpha[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* A */
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* B */
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* C */
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, /* D */
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* E */
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* F */
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* G */
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* H */
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* I */
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* J */
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* K */
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* L */
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* M */
        {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, /* N */
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* O */
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* P */
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* Q */
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* R */
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* S */
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* T */
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* U */
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* V */
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, /* W */
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* X */
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* Y */
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* Z */
    };

    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z')
        return k_alpha[ch - 'A'];
    if (ch >= '0' && ch <= '9')
        return k_digits[ch - '0'];
    if (ch == '-')
        return k_dash;
    if (ch == ':')
        return k_colon;
    return k_blank;
}

static int hud_text_ink(const char *text, int len, int rx, int ry)
{
    if (ry < 0 || ry >= HUD_TEXT_H || rx < 0 || rx >= len * HUD_GLYPH_STEP - 1)
        return 0;
    int col = rx % HUD_GLYPH_STEP;
    if (col >= HUD_GLYPH_W)
        return 0;
    int idx = rx / HUD_GLYPH_STEP;
    uint8_t row_bits = hud_glyph(text[idx])[ry];
    return (row_bits & (1u << (HUD_GLYPH_W - 1 - col))) != 0u;
}

static int hud_has_outline(const char *text, int len, int rx, int dy)
{
    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            if ((ox != 0 || oy != 0) &&
                hud_text_ink(text, len, rx + ox, dy + oy)) {
                return 1;
            }
        }
    }
    return 0;
}

static void hud_draw_name_row(uint32_t *out, uint16_t (*row_map)[4],
                              int width, int bx, int dy,
                              const char *text, int len)
{
    static const uint32_t k_grad[HUD_TEXT_H] = {
        0xFFFFF8D8u,
        0xFFFFEC9Eu,
        0xFFFFDC68u,
        0xFFFFCC42u,
        0xFFF4B62Cu,
        0xFFE49E1Eu,
        0xFFD08616u,
    };

    if (len <= 0)
        return;
    int tw = len * HUD_GLYPH_STEP - 1;
    for (int rx = -1; rx <= tw; ++rx) {
        int px = bx + rx;
        if (px < 0 || px >= width)
            continue;
        int ink = hud_text_ink(text, len, rx, dy);
        if (!ink && !hud_has_outline(text, len, rx, dy))
            continue;
        if (out)
            out[px] = ink ? k_grad[dy] : 0xFF000000u;
        if (row_map) {
            row_map[px][2] = 0u;
            row_map[px][3] = 0x00FFu;
        }
    }
}

static const char *hud_fighter_name(uint16_t id, int slot)
{
    static const char *const k_names[10] = {
        "SHADOW",
        "RAX",
        "BLADE",
        "JETTA",
        "SLASH",
        "TRIDENT",
        "XAVIER",
        "MIDKNIGHT",
        "LARCEN",
        "ETERNAL CHAMPION",
    };

    if (id >= 10u)
        return NULL;
    if (id == 9u && ec_boss_is_enabled()) {
        switch (ec_boss_get_form(slot)) {
        case 1u: return "CHAMPION: DRAGON";
        case 2u: return "CHAMPION: FALCON";
        case 3u: return "CHAMPION: SHARK";
        case 4u: return "CHAMPION: TIGER";
        default: break;
        }
    }
    return k_names[id];
}

static void hud_bars_visible(const uint8_t *wram, int *out_p1, int *out_p2)
{
    int p1 = 0;
    int p2 = 0;
    int reserved = (int)hud_ram16(wram, 0xDF7Au) - 1;
    if (reserved > 16)
        reserved = 16;
    for (int i = 0; i < reserved; ++i) {
        uint32_t off = 0xDF7Eu + (uint32_t)i * 8u;
        int sy = (int)(hud_ram16(wram, off) & 0x3FFu) - 128;
        int sx = (int)(hud_ram16(wram, off + 6u) & 0x3FFu) - 128;
        if (sy >= 10 && sy <= 20) {
            if (sx >= 20 && sx <= 150)
                p1 = 1;
            else if (sx >= 170 && sx <= 300)
                p2 = 1;
        }
    }
    *out_p1 = p1;
    *out_p2 = p2;
}

static void hud_names_apply_line(const uint8_t *wram, const uint8_t *reg,
                                 const uint16_t *cram, uint32_t *out,
                                 uint16_t (*row_map)[4], int width, int line)
{
    if (!s_enabled || !wram || !reg || !cram || (!out && !row_map) || width < 320 ||
        line < HUD_TEXT_Y0 - 1 || line > HUD_TEXT_Y0 + HUD_TEXT_H) {
        return;
    }

    if ((reg[1] & 0x40u) == 0u)
        return;

    uint16_t st = hud_ram16(wram, 0xFD64u);
    if (!(st == 14u || st == 15u || (st >= 17u && st <= 27u)))
        return;

    int non_black = 0;
    for (int i = 0; i < 64; ++i) {
        if ((cram[i] & 0x0EEEu) != 0u) {
            non_black = 1;
            break;
        }
    }
    if (!non_black)
        return;

    int p1_vis = 0;
    int p2_vis = 0;
    hud_bars_visible(wram, &p1_vis, &p2_vis);
    if (!p1_vis && !p2_vis)
        return;

    int left = (width - 320) / 2;
    int dy = line - HUD_TEXT_Y0;

    if (p1_vis) {
        const char *name1 = hud_fighter_name(hud_ram16(wram, 0x9CBEu), 0);
        if (name1) {
            int len1 = (int)strlen(name1);
            hud_draw_name_row(out, row_map, width, left + HUD_P1_X, dy, name1, len1);
        }
    }

    if (p2_vis) {
        const char *name2 = hud_fighter_name(hud_ram16(wram, 0x9CBCu), 1);
        if (name2) {
            int len2 = (int)strlen(name2);
            int tw2 = len2 * HUD_GLYPH_STEP - 1;
            int p2_x = left + HUD_P2_RIGHT_X - (tw2 - 1);
            hud_draw_name_row(out, row_map, width, p2_x, dy, name2, len2);
        }
    }
}

void ec_hud_names_draw_line_snap(const uint8_t *wram, const uint8_t *reg,
                                 const uint16_t *cram, uint32_t *out,
                                 int width, int line)
{
    hud_names_apply_line(wram, reg, cram, out, NULL, width, line);
}

void ec_hud_names_mask_hd_row(const struct GVDP *vdp, int width, int line,
                              uint16_t (*row_map)[4])
{
    if (!s_enabled || !vdp || !row_map)
        return;
    hud_names_apply_line(g_ram, vdp->reg, vdp->cram, NULL, row_map, width, line);
}

void ec_hud_names_draw_line(const struct GVDP *vdp, uint32_t *out, int width, int line)
{
    if (!s_enabled || !vdp)
        return;
    ec_hud_names_draw_line_snap(g_ram, vdp->reg, vdp->cram, out, width, line);
}
