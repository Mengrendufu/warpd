//============================================================================
#ifndef CB_DRAW_H_
#define CB_DRAW_H_

#include <stdbool.h>
#include <stdint.h>

//============================================================================
// Owning thread for the overlay windows and for the hint topology: it generates
// the candidates, filters them by the typed prefix, performs the absolute jump
// and reports back to the broker. The broker only forwards keys.
bool CB_Draw_start(void);
void CB_Draw_stop(void);

// ControlBroker -> Draw. Signals only: no scene is handed over, because the
// topology belongs to this side.
bool CB_Draw_hintEnter(void);
bool CB_Draw_hintKey(uint8_t keyCode, uint8_t pressed);
bool CB_Draw_hintLeave(void);

#endif // CB_DRAW_H_
