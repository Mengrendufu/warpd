//============================================================================
#ifndef BSP_MOUSE_H_
#define BSP_MOUSE_H_

#include <stdbool.h>

//============================================================================
typedef enum {
    BSP_MOUSE_BTN_LEFT = 0,
    BSP_MOUSE_BTN_RIGHT
} BSP_MouseButton;

//============================================================================
void BSP_mouseGetPosition(int * const x, int * const y);
void BSP_mouseMoveTo(int const x, int const y);
void BSP_mouseMoveRel(int const dx, int const dy);

// down = press, up = release; a press without a release stays pressed.
void BSP_mouseButton(BSP_MouseButton const button, bool const pressed);

// Wheel notches: positive V = down, positive H = right.
void BSP_mouseScrollV(int const units);
void BSP_mouseScrollH(int const units);

#endif // BSP_MOUSE_H_
