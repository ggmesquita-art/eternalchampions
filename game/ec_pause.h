#ifndef EC_PAUSE_H
#define EC_PAUSE_H

#include <stdint.h>

/*
 * ec_pause — Host-only PAUSE sub-menu overlay ("RESUME" / "EXIT TO MENU")
 * for Main_PauseLoop ($002718) without patching the ROM (F3).
 */

int  ec_pause_instruction_hook(uint32_t pc);
int  ec_pause_is_active(void);
void ec_pause_draw_line(uint32_t *out, int width, int line);
void ec_pause_reset(void);

#endif /* EC_PAUSE_H */
