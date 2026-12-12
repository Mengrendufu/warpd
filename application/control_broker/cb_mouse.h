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
    CB_MOUSE_BTN_RIGHT,
    CB_MOUSE_BTN_BACK,
    CB_MOUSE_BTN_FORWARD
} CB_MouseButton;

//............................................................................
// Continuous quantities only: intents that can be set repeatedly without side
// effects. Edge/pairing semantics live in the state machines above this.
typedef struct {
    bool left;
    bool right;
    bool up;
    bool down;

    CB_MouseTier tier;

    int32_t remX; // sub-pixel remainder, 1/CB_MOUSE_SUBPX px
    int32_t remY;

    int8_t scrollUnitV; // signed notches per trigger, 0 = idle
    int8_t scrollUnitH;
    int32_t scrollRemV; // 1/CB_MOUSE_SUBPX notch
    int32_t scrollRemH;
} CB_Mouse;

//============================================================================
void CB_Mouse_reset(CB_Mouse * const me);

void CB_Mouse_setAxis(CB_Mouse * const me, CB_MouseAxis axis, bool pressed);
void CB_Mouse_setScroll(CB_Mouse * const me, CB_MouseScrollAxis axis,
                        int units, bool pressed);
void CB_Mouse_setTier(CB_Mouse * const me, CB_MouseTier tier);

bool CB_Mouse_isMoving(CB_Mouse const * const me);
bool CB_Mouse_isScrolling(CB_Mouse const * const me);

// Computes this tick's whole-pixel step. Returns false when nothing is due.
bool CB_Mouse_step(CB_Mouse * const me, int * const dx, int * const dy);

// Applies one tick: movement and scrolling.
void CB_Mouse_tick(CB_Mouse * const me);

// The first step of a motion episode (called on entering the moving state).
void CB_Mouse_kick(CB_Mouse * const me);

// Raw button actions. They touch no model -- pairing belongs to the clicker
// state machine, and the injection itself is stateless.
void CB_Mouse_click(CB_MouseButton button, uint8_t mods);
void CB_Mouse_button(CB_MouseButton button, bool pressed);

#endif // CB_MOUSE_H_
