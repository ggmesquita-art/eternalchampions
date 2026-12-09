/*
 * ec_pause.c — Opt-in-safe host PAUSE sub-menu ("RESUME" / "EXIT TO MENU") (F3).
 *
 * Hooks Main_PauseLoop ($002718, $002750, $00276E), Main_OuterMode ($002596),
 * and Main_BootRetry ($002306) via g_game_spec.instruction_hook returning 0
 * (no ROM patches, no 68k stack manipulation). Only mutates RAM on user-chosen
 * pause navigation/exit inside interactive pause.
 */

#include "ec_pause.h"
#include "genesis_bus.h"     /* GPAD_* */
#include "genesis_runtime.h" /* g_ram */
#include "sim_step.h"        /* genesis_sim_pad */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int      s_pause_active = 0;
static int      s_pause_sel = 0;          /* 0 = RESUME, 1 = EXIT TO MENU */
static int      s_pause_exit_pending = 0;
static uint16_t s_pause_prev_pad[2] = { 0u, 0u };
static int      s_pause_dbg = -1;

static int pause_dbg_enabled(void)
{
    if (s_pause_dbg < 0) {
        const char *e = getenv("EC_PAUSE_DBG");
        s_pause_dbg = (e && *e && *e != '0') ? 1 : 0;
    }
    return s_pause_dbg;
}

static uint16_t pause_ram16(uint32_t addr)
{
    uint32_t a = addr & 0xFFFFu;
    return (uint16_t)(((uint16_t)g_ram[a] << 8) | g_ram[(a + 1u) & 0xFFFFu]);
}

static void pause_ram16_write(uint32_t addr, uint16_t val)
{
    uint32_t a = addr & 0xFFFFu;
    g_ram[a] = (uint8_t)(val >> 8);
    g_ram[(a + 1u) & 0xFFFFu] = (uint8_t)(val & 0xFFu);
}

void ec_pause_reset(void)
{
    s_pause_active = 0;
    s_pause_sel = 0;
    s_pause_exit_pending = 0;
    s_pause_prev_pad[0] = 0u;
    s_pause_prev_pad[1] = 0u;
}

int ec_pause_is_active(void)
{
    return s_pause_active;
}

int ec_pause_instruction_hook(uint32_t pc)
{
    switch (pc) {
    case 0x002718u: /* Main_PauseLoop entry */
        s_pause_active = 1;
        s_pause_sel = 0;
        s_pause_exit_pending = 0;
        s_pause_prev_pad[0] = genesis_sim_pad(0);
        s_pause_prev_pad[1] = genesis_sim_pad(1);
        if (pause_dbg_enabled())
            fprintf(stderr, "[EC_PAUSE] enter 2718 pad0=%04X fd55=%02X fd64=%u\n",
                    s_pause_prev_pad[0], g_ram[0xFD55u], pause_ram16(0xFD64u));
        return 0;

    case 0x002750u: { /* After Frame_RunN(0) inside Main_PauseLoop, before Start check */
        uint16_t pad0 = genesis_sim_pad(0);
        uint16_t pad1 = genesis_sim_pad(1);
        uint16_t edge0 = (uint16_t)(pad0 & (uint16_t)~s_pause_prev_pad[0]);
        uint16_t edge1 = (uint16_t)(pad1 & (uint16_t)~s_pause_prev_pad[1]);
        s_pause_prev_pad[0] = pad0;
        s_pause_prev_pad[1] = pad1;

        if (!s_pause_active) {
            /* Recovered inside pause (e.g. state load while paused). */
            s_pause_active = 1;
            s_pause_sel = 0;
            if (pause_dbg_enabled())
                fprintf(stderr, "[EC_PAUSE] recover 2750 pad0=%04X fd55=%02X\n",
                        pad0, g_ram[0xFD55u]);
            return 0;
        }

        uint16_t edge = (uint16_t)(edge0 | edge1);
        if (edge & (GPAD_UP | GPAD_DOWN)) {
            s_pause_sel ^= 1;
            if (pause_dbg_enabled())
                fprintf(stderr, "[EC_PAUSE] 2750 sel=%d edge=%04X\n", s_pause_sel, edge);
        }

        int start_pressed = ((g_ram[0xFD55u] & 0x80u) != 0) ||
                            ((g_ram[0xFD57u] & 0x80u) != 0);
        int ac_pressed = ((edge & (GPAD_A | GPAD_C)) != 0) &&
                         ((pad0 & GPAD_START) == 0) && ((pad1 & GPAD_START) == 0);

        if (s_pause_sel == 0) {
            if (start_pressed || ac_pressed) {
                s_pause_active = 0;
                if (!start_pressed)
                    g_ram[0xFD55u] |= 0x80u;
                if (pause_dbg_enabled())
                    fprintf(stderr, "[EC_PAUSE] 2750 RESUME start=%d ac=%d\n",
                            start_pressed, ac_pressed);
            }
        } else {
            if (start_pressed || ac_pressed) {
                s_pause_active = 0;
                s_pause_exit_pending = 1;
                g_ram[0xFD55u] |= 0x80u; /* Forces loc_276E unpause -> $2572 */
                if (pause_dbg_enabled())
                    fprintf(stderr, "[EC_PAUSE] 2750 EXIT_TO_MENU start=%d ac=%d\n",
                            start_pressed, ac_pressed);
            }
        }
        return 0;
    }

    case 0x00276Eu: /* loc_276E unpause */
        s_pause_active = 0;
        if (pause_dbg_enabled())
            fprintf(stderr, "[EC_PAUSE] 276E unpause exit_pending=%d\n", s_pause_exit_pending);
        return 0;

    case 0x002596u: /* Main_OuterMode before $FD61 bit 7 exit check */
        if (s_pause_exit_pending) {
            if (pause_dbg_enabled())
                fprintf(stderr, "[EC_PAUSE] 2596 exit_pending! fd61=%02X fd64=%u 9c7e=%04X\n",
                        g_ram[0xFD61u], pause_ram16(0xFD64u), pause_ram16(0x9C7Eu));
            g_ram[0xFD61u] |= 0x80u;
            pause_ram16_write(0x9C7Eu, 0x0001u); /* Skip instant replay $B56C */
        }
        return 0;

    case 0x002306u: /* Main_BootRetry after Sub_246E returns, before tst.w $9CB6 */
        if (s_pause_exit_pending) {
            if (pause_dbg_enabled())
                fprintf(stderr, "[EC_PAUSE] 2306 exit_pending! 9cb6=%04X 9cb0=%04X\n",
                        pause_ram16(0x9CB6u), pause_ram16(0x9CB0u));
            pause_ram16_write(0x9CB6u, 0x0001u); /* State 1 = Main Menu */
            pause_ram16_write(0x9CB2u, 0x0000u);
            pause_ram16_write(0x9424u, 0x0000u);
            pause_ram16_write(0x9350u, 0x0000u);
            pause_ram16_write(0x934Eu, 0x0000u);
            pause_ram16_write(0x9352u, 0x0000u);
            pause_ram16_write(0x9CCCu, 0x0000u);
            pause_ram16_write(0x9CCAu, 0x0000u);
            pause_ram16_write(0x9CBEu, 0x0000u);
            pause_ram16_write(0x9CBCu, 0x0000u);
            g_ram[0x936Cu] = 0u;
            s_pause_exit_pending = 0;
        }
        return 0;

    default:
        return 0;
    }
}

/* 5x7 uppercase bitmap glyphs (each row in low 5 bits, MSB=left pixel) */
static const uint8_t *pause_glyph(char ch)
{
    static const uint8_t g_space[7] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t g_arrow[7] = { 0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10 };
    static const uint8_t g_E[7]     = { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F };
    static const uint8_t g_I[7]     = { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F };
    static const uint8_t g_M[7]     = { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 };
    static const uint8_t g_N[7]     = { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 };
    static const uint8_t g_O[7]     = { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E };
    static const uint8_t g_R[7]     = { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 };
    static const uint8_t g_S[7]     = { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E };
    static const uint8_t g_T[7]     = { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 };
    static const uint8_t g_U[7]     = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E };
    static const uint8_t g_X[7]     = { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 };

    switch (ch) {
    case '>': return g_arrow;
    case 'E': return g_E;
    case 'I': return g_I;
    case 'M': return g_M;
    case 'N': return g_N;
    case 'O': return g_O;
    case 'R': return g_R;
    case 'S': return g_S;
    case 'T': return g_T;
    case 'U': return g_U;
    case 'X': return g_X;
    default:  return g_space;
    }
}

static void pause_draw_text_row(uint32_t *out, int bx, int dy,
                                const char *text, uint32_t fg)
{
    if (dy < 0 || dy >= 7)
        return;
    int cx = bx;
    for (int i = 0; text[i]; ++i, cx += 6) {
        uint8_t bits = pause_glyph(text[i])[dy];
        for (int col = 0; col < 5; ++col) {
            if (bits & (1u << (4 - col))) {
                out[cx + col + 1] = 0xFF000000u; /* 1px drop shadow */
                out[cx + col]     = fg;
            }
        }
    }
}

void ec_pause_draw_line(uint32_t *out, int width, int line)
{
    if (!s_pause_active || !out || width < 160)
        return;

    const int box_w = 124;
    const int box_h = 36;
    const int x0 = (width - box_w) / 2;
    const int y0 = 116;

    if (line < y0 || line >= y0 + box_h)
        return;

    int ry = line - y0;
    for (int rx = 0; rx < box_w; ++rx) {
        int px = x0 + rx;
        if (rx == 0 || rx == box_w - 1 || ry == 0 || ry == box_h - 1) {
            out[px] = 0xFF3A5298u;
        } else if (rx == 1 || rx == box_w - 2 || ry == 1 || ry == box_h - 2) {
            out[px] = 0xFFB8CCE8u;
        } else {
            /* Subtle dark navy translucent-look fill (blend 75% navy + 25% scene) */
            uint32_t bg = out[px];
            uint32_t r = ((bg >> 16) & 0xFFu) >> 2;
            uint32_t g = ((bg >> 8)  & 0xFFu) >> 2;
            uint32_t b = (bg & 0xFFu) >> 2;
            out[px] = 0xFF000000u | ((8u + r) << 16) | ((14u + g) << 8) | (32u + b);
        }
    }

    const int tx = x0 + 20;
    if (ry >= 8 && ry < 15) {
        const char *t0 = (s_pause_sel == 0) ? "> RESUME" : "  RESUME";
        uint32_t fg0 = (s_pause_sel == 0) ? 0xFFFFD848u : 0xFFB8C4DCu;
        pause_draw_text_row(out, tx, ry - 8, t0, fg0);
    } else if (ry >= 21 && ry < 28) {
        const char *t1 = (s_pause_sel == 1) ? "> EXIT TO MENU" : "  EXIT TO MENU";
        uint32_t fg1 = (s_pause_sel == 1) ? 0xFFFFD848u : 0xFFB8C4DCu;
        pause_draw_text_row(out, tx, ry - 21, t1, fg1);
    }
}
