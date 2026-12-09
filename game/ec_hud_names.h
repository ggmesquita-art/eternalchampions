#ifndef EC_HUD_NAMES_H
#define EC_HUD_NAMES_H

#include <stdint.h>

struct GVDP;

void ec_hud_names_set_enabled(int enabled);
int  ec_hud_names_is_enabled(void);

void ec_hud_names_draw_line(const struct GVDP *vdp, uint32_t *out, int width, int line);
void ec_hud_names_draw_line_snap(const uint8_t *wram, const uint8_t *reg,
                                 const uint16_t *cram, uint32_t *out,
                                 int width, int line);
void ec_hud_names_mask_hd_row(const struct GVDP *vdp, int width, int line,
                              uint16_t (*row_map)[4]);

#endif
