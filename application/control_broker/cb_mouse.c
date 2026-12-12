//============================================================================
#include "bsp_mouse.h"
#include "cb_mouse.h"

//============================================================================
static int32_t CB_Mouse_speedOf(CB_MouseTier const tier) {
    switch (tier) {
        case CB_MOUSE_TIER_SUPER_SLOW: {
            return 60;
        }
        case CB_MOUSE_TIER_SLOW: {
            return 150;
        }
        case CB_MOUSE_TIER_FAST: {
            return 900;
        }
        default: {
            return 300;
        }
    }
}

static BSP_MouseButton CB_Mouse_buttonOf(CB_MouseButton const button) {
    switch (button) {
        case CB_MOUSE_BTN_RIGHT: {
            return BSP_MOUSE_BTN_RIGHT;
        }
        case CB_MOUSE_BTN_BACK: {
            return BSP_MOUSE_BTN_BACK;
        }
        case CB_MOUSE_BTN_FORWARD: {
            return BSP_MOUSE_BTN_FORWARD;
        }
        default: {
            return BSP_MOUSE_BTN_LEFT;
        }
    }
}

//............................................................................
void CB_Mouse_reset(CB_Mouse * const me) {
    me->left = false;
    me->right = false;
    me->up = false;
    me->down = false;

    me->tier = CB_MOUSE_TIER_NORMAL;
    me->remX = 0;
    me->remY = 0;

    me->scrollUnitV = 0;
    me->scrollUnitH = 0;
    me->scrollRemV = 0;
    me->scrollRemH = 0;
}

//............................................................................
void CB_Mouse_setAxis(CB_Mouse * const me, CB_MouseAxis const axis,
                      bool const pressed) {
    bool const wasMoving = CB_Mouse_isMoving(me);

    switch (axis) {
        case CB_MOUSE_AXIS_LEFT: {
            me->left = pressed;
            break;
        }
        case CB_MOUSE_AXIS_RIGHT: {
            me->right = pressed;
            break;
        }
        case CB_MOUSE_AXIS_UP: {
            me->up = pressed;
            break;
        }
        case CB_MOUSE_AXIS_DOWN: {
            me->down = pressed;
            break;
        }
        default: {
            return;
        }
    }

    if (wasMoving && !CB_Mouse_isMoving(me)) {
        me->remX = 0;
        me->remY = 0;
    }
}

//............................................................................
void CB_Mouse_setScroll(CB_Mouse * const me, CB_MouseScrollAxis const axis,
                        int const units, bool const pressed) {
    if (axis == CB_MOUSE_SCROLL_H) {
        me->scrollUnitH = pressed ? (int8_t)units : 0;
        if (!pressed) {
            me->scrollRemH = 0;
        }
    } else {
        me->scrollUnitV = pressed ? (int8_t)units : 0;
        if (!pressed) {
            me->scrollRemV = 0;
        }
    }
}

//............................................................................
void CB_Mouse_setTier(CB_Mouse * const me, CB_MouseTier const tier) {
    me->tier = tier;
}

//............................................................................
bool CB_Mouse_isMoving(CB_Mouse const * const me) {
    return me->left || me->right || me->up || me->down;
}

//............................................................................
bool CB_Mouse_isScrolling(CB_Mouse const * const me) {
    return (me->scrollUnitV != 0) || (me->scrollUnitH != 0);
}

//............................................................................
bool CB_Mouse_step(CB_Mouse * const me, int * const dx, int * const dy) {
    int32_t const speed = CB_Mouse_speedOf(me->tier);
    int32_t vx = 0;
    int32_t vy = 0;
    int stepX;
    int stepY;

    if (me->left) {
        vx -= speed;
    }
    if (me->right) {
        vx += speed;
    }
    if (me->up) {
        vy -= speed;
    }
    if (me->down) {
        vy += speed;
    }

    me->remX += vx * CB_MOUSE_TICK_MS;
    me->remY += vy * CB_MOUSE_TICK_MS;

    stepX = (int)(me->remX / CB_MOUSE_SUBPX);
    stepY = (int)(me->remY / CB_MOUSE_SUBPX);

    if ((stepX == 0) && (stepY == 0)) {
        return false;
    }

    me->remX -= (int32_t)stepX * CB_MOUSE_SUBPX;
    me->remY -= (int32_t)stepY * CB_MOUSE_SUBPX;

    *dx = stepX;
    *dy = stepY;
    return true;
}

//............................................................................
void CB_Mouse_tick(CB_Mouse * const me) {
    int dx = 0;
    int dy = 0;
    int notchesV;
    int notchesH;

    if (CB_Mouse_step(me, &dx, &dy)) {
        BSP_mouseMoveRel(dx, dy);
    }

    if (me->scrollUnitV != 0) {
        me->scrollRemV += (int32_t)me->scrollUnitV
                          * CB_MOUSE_SCROLL_NOTCH_PER_S * CB_MOUSE_TICK_MS;
        notchesV = (int)(me->scrollRemV / CB_MOUSE_SUBPX);
        if (notchesV != 0) {
            me->scrollRemV -= (int32_t)notchesV * CB_MOUSE_SUBPX;
            BSP_mouseScrollV(notchesV);
        }
    }

    if (me->scrollUnitH != 0) {
        me->scrollRemH += (int32_t)me->scrollUnitH
                          * CB_MOUSE_SCROLL_NOTCH_PER_S * CB_MOUSE_TICK_MS;
        notchesH = (int)(me->scrollRemH / CB_MOUSE_SUBPX);
        if (notchesH != 0) {
            me->scrollRemH -= (int32_t)notchesH * CB_MOUSE_SUBPX;
            BSP_mouseScrollH(notchesH);
        }
    }
}

//............................................................................
// The first step of a motion episode, executed on entering the moving state:
// one immediate notch per active scroll axis and one immediate movement step,
// so a tap produces a visible effect instead of waiting for the tick rate.
void CB_Mouse_kick(CB_Mouse * const me) {
    int dx = 0;
    int dy = 0;

    if (me->scrollUnitV != 0) {
        BSP_mouseScrollV((int)me->scrollUnitV);
    }
    if (me->scrollUnitH != 0) {
        BSP_mouseScrollH((int)me->scrollUnitH);
    }

    if (CB_Mouse_isMoving(me)) {
        int32_t const speed = CB_Mouse_speedOf(me->tier);

        if (me->left) {
            me->remX -= speed * CB_MOUSE_TICK_MS;
        }
        if (me->right) {
            me->remX += speed * CB_MOUSE_TICK_MS;
        }
        if (me->up) {
            me->remY -= speed * CB_MOUSE_TICK_MS;
        }
        if (me->down) {
            me->remY += speed * CB_MOUSE_TICK_MS;
        }
    }

    if (CB_Mouse_step(me, &dx, &dy)) {
        BSP_mouseMoveRel(dx, dy);
    }
}

//............................................................................
void CB_Mouse_click(CB_MouseButton const button, uint8_t const mods) {
    BSP_mouseClick(CB_Mouse_buttonOf(button), mods);
}

//............................................................................
void CB_Mouse_button(CB_MouseButton const button, bool const pressed) {
    BSP_mouseButton(CB_Mouse_buttonOf(button), pressed);
}
