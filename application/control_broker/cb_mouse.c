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
    return (button == CB_MOUSE_BTN_RIGHT) ? BSP_MOUSE_BTN_RIGHT
                                          : BSP_MOUSE_BTN_LEFT;
}

static bool * CB_Mouse_flagOf(CB_Mouse * const me, CB_MouseButton const button) {
    return (button == CB_MOUSE_BTN_RIGHT) ? &me->rightDown : &me->leftDown;
}

//............................................................................
static bool CB_Mouse_needsTick(CB_Mouse const * const me) {
    return me->moving || me->scrolling;
}

static CB_MouseEdge CB_Mouse_edgeOf(bool const wasTicking,
                                    CB_Mouse const * const me) {
    bool const ticking = CB_Mouse_needsTick(me);

    if (ticking && !wasTicking) {
        return CB_MOUSE_EDGE_STARTED;
    }
    if (!ticking && wasTicking) {
        return CB_MOUSE_EDGE_STOPPED;
    }
    return CB_MOUSE_EDGE_NONE;
}

void CB_Mouse_reset(CB_Mouse * const me) {
    me->left = false;
    me->right = false;
    me->up = false;
    me->down = false;

    me->moving = false;

    me->leftDown = false;
    me->rightDown = false;

    me->tier = CB_MOUSE_TIER_NORMAL;
    me->remX = 0;
    me->remY = 0;

    me->scrollUnitV = 0;
    me->scrollUnitH = 0;
    me->scrollRemV = 0;
    me->scrollRemH = 0;

    me->moving = false;
    me->scrolling = false;
}

//............................................................................
void CB_Mouse_stop(CB_Mouse * const me) {
    me->left = false;
    me->right = false;
    me->up = false;
    me->down = false;

    me->scrollUnitV = 0;
    me->scrollUnitH = 0;
    me->scrollRemV = 0;
    me->scrollRemH = 0;

    me->moving = false;
    me->scrolling = false;
    me->remX = 0;
    me->remY = 0;
}

//............................................................................
CB_MouseEdge CB_Mouse_setAxis(CB_Mouse * const me, CB_MouseAxis const axis,
                              bool const pressed) {
    bool const wasTicking = CB_Mouse_needsTick(me);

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
            return CB_MOUSE_EDGE_NONE;
        }
    }

    me->moving = me->left || me->right || me->up || me->down;
    if (!me->moving) {
        me->remX = 0;
        me->remY = 0;
    }

    return CB_Mouse_edgeOf(wasTicking, me);
}

//............................................................................
CB_MouseEdge CB_Mouse_setScroll(CB_Mouse * const me,
                                CB_MouseScrollAxis const axis,
                                int const units, bool const pressed) {
    bool const wasTicking = CB_Mouse_needsTick(me);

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

    me->scrolling = (me->scrollUnitV != 0) || (me->scrollUnitH != 0);

    return CB_Mouse_edgeOf(wasTicking, me);
}

//............................................................................
void CB_Mouse_setTier(CB_Mouse * const me, CB_MouseTier const tier) {
    me->tier = tier;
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
void CB_Mouse_click(CB_Mouse * const me, CB_MouseButton const button) {
    (void)me;

    BSP_mouseButton(CB_Mouse_buttonOf(button), true);
    BSP_mouseButton(CB_Mouse_buttonOf(button), false);
}

//............................................................................
void CB_Mouse_press(CB_Mouse * const me, CB_MouseButton const button) {
    bool * const flag = CB_Mouse_flagOf(me, button);

    if (*flag) {
        return;
    }
    *flag = true;
    BSP_mouseButton(CB_Mouse_buttonOf(button), true);
}

//............................................................................
void CB_Mouse_release(CB_Mouse * const me, CB_MouseButton const button) {
    bool * const flag = CB_Mouse_flagOf(me, button);

    if (!*flag) {
        return;
    }
    *flag = false;
    BSP_mouseButton(CB_Mouse_buttonOf(button), false);
}

//............................................................................
void CB_Mouse_releaseAll(CB_Mouse * const me) {
    CB_Mouse_release(me, CB_MOUSE_BTN_LEFT);
    CB_Mouse_release(me, CB_MOUSE_BTN_RIGHT);
    CB_Mouse_stop(me);
}
