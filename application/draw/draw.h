//============================================================================
#ifndef DRAW_H_
#define DRAW_H_

#include <stdbool.h>
#include <stdint.h>

//============================================================================
// The overlay thread: a plain Win32 thread that sits beside the active objects
// instead of inside one. It owns the windows, the hint topology, the prefix
// filtering and the absolute jump, and reports the finished selection through
// the sink below, so it never has to know who is listening.
typedef void (*Draw_Sink_HintDone)(void);

typedef struct {
    Draw_Sink_HintDone hintDone;
} Draw_Vtbl;

void Draw_mountVtbl(Draw_Vtbl const * const vtbl);
void Draw_ctor(void);

bool Draw_start(void);
void Draw_stop(void);

// Application -> Draw. Signals only: no scene is handed over, because the
// topology belongs to this side.
bool Draw_hintEnter(void);
bool Draw_hintKey(uint8_t keyCode, uint8_t pressed);
bool Draw_hintLeave(void);

// Proxy indicator, shown in the primary screen's bottom-left corner.
bool Draw_proxyOn(void);
bool Draw_proxyOff(void);

#endif // DRAW_H_
