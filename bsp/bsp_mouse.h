//============================================================================
#ifndef BSP_MOUSE_H_
#define BSP_MOUSE_H_

#include <stdbool.h>
#include <stdint.h>

//============================================================================
typedef enum {
    BSP_MOUSE_BTN_LEFT = 0,
    BSP_MOUSE_BTN_RIGHT,
    BSP_MOUSE_BTN_BACK,    // XBUTTON1: the browser's back
    BSP_MOUSE_BTN_FORWARD  // XBUTTON2: the browser's forward
} BSP_MouseButton;

// What the user was holding when a click was asked for. The pump swallows the
// keys while the proxy runs, so the application never sees them; a click has to
// carry them itself to become a shift-click, ctrl-click or alt-click.
#define BSP_MOUSE_MOD_SHIFT 0x01U
#define BSP_MOUSE_MOD_CTRL 0x02U
#define BSP_MOUSE_MOD_ALT 0x04U

//============================================================================
void BSP_mouseGetPosition(int * const x, int * const y);
void BSP_mouseMoveTo(int const x, int const y);
void BSP_mouseMoveRel(int const dx, int const dy);

// down = press, up = release; a press without a release stays pressed.
void BSP_mouseButton(BSP_MouseButton const button, bool const pressed);

// One press and release, with the given modifiers held around it.
void BSP_mouseClick(BSP_MouseButton const button, uint8_t const mods);

// Wheel notches: positive V = down, positive H = right.
void BSP_mouseScrollV(int const units);
void BSP_mouseScrollH(int const units);

#endif // BSP_MOUSE_H_
