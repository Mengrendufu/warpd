//============================================================================
#ifndef CB_MOUSE_H_
#define CB_MOUSE_H_

#include <stdbool.h>
#include <stdint.h>

//============================================================================
#define CB_MOUSE_TICK_MS 10
#define CB_MOUSE_SUBPX 1000

// Wheel notches per second for one scroll unit.
#define CB_MOUSE_SCROLL_NOTCH_PER_S 12

//............................................................................
typedef enum {
    CB_MOUSE_AXIS_LEFT = 0,
    CB_MOUSE_AXIS_RIGHT,
    CB_MOUSE_AXIS_UP,
    CB_MOUSE_AXIS_DOWN
} CB_MouseAxis;

typedef enum {
    CB_MOUSE_SCROLL_V = 0,
    CB_MOUSE_SCROLL_H
} CB_MouseScrollAxis;

typedef enum {
    CB_MOUSE_TIER_SUPER_SLOW = 0,
    CB_MOUSE_TIER_SLOW,
    CB_MOUSE_TIER_NORMAL,
    CB_MOUSE_TIER_FAST
} CB_MouseTier;

typedef enum {
    CB_MOUSE_BTN_LEFT = 0,
    CB_MOUSE_BTN_RIGHT
} CB_MouseButton;

// Reported after an intent change so the caller can drive the tick.
typedef enum {
    CB_MOUSE_EDGE_NONE = 0,
    CB_MOUSE_EDGE_STARTED, // needs the tick: arm it
    CB_MOUSE_EDGE_STOPPED  // nothing left to animate: disarm it
} CB_MouseEdge;

//............................................................................
typedef struct {
    bool left;
    bool right;
    bool up;
    bool down;

    bool leftDown;
    bool rightDown;

    CB_MouseTier tier;

    int32_t remX; // sub-pixel remainder, 1/CB_MOUSE_SUBPX px
    int32_t remY;

    int8_t scrollUnitV; // signed notches per trigger, 0 = idle
    int8_t scrollUnitH;
    int32_t scrollRemV; // 1/CB_MOUSE_SUBPX notch
    int32_t scrollRemH;

    bool moving;   // a direction is held
    bool scrolling; // a scroll axis is held
} CB_Mouse;

//============================================================================
void CB_Mouse_reset(CB_Mouse * const me);
void CB_Mouse_stop(CB_Mouse * const me);

CB_MouseEdge CB_Mouse_setAxis(CB_Mouse * const me, CB_MouseAxis axis,
                              bool pressed);
CB_MouseEdge CB_Mouse_setScroll(CB_Mouse * const me, CB_MouseScrollAxis axis,
                                int units, bool pressed);
void CB_Mouse_setTier(CB_Mouse * const me, CB_MouseTier tier);

// Computes this tick's whole-pixel step. Returns false when nothing is due.
bool CB_Mouse_step(CB_Mouse * const me, int * const dx, int * const dy);

// Applies one tick: movement and scrolling.
void CB_Mouse_tick(CB_Mouse * const me);

// One-shot and holdable button actions.
void CB_Mouse_click(CB_Mouse * const me, CB_MouseButton button);
void CB_Mouse_press(CB_Mouse * const me, CB_MouseButton button);
void CB_Mouse_release(CB_Mouse * const me, CB_MouseButton button);

// Releases every button this layer still holds (leaving proxy).
void CB_Mouse_releaseAll(CB_Mouse * const me);

#endif // CB_MOUSE_H_
