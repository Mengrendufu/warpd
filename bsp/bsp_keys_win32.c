//============================================================================
#include <windows.h>
#include <stdbool.h>

#include "bsp_keys.h"

//============================================================================
BSP_Key BSP_keyFromNative(unsigned int nativeKey) {
    switch (nativeKey) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:            return BSP_KEY_SHIFT;
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:          return BSP_KEY_CONTROL;
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:             return BSP_KEY_ALT;
    case VK_LWIN:
    case VK_RWIN:              return BSP_KEY_META;

    case VK_CAPITAL:           return BSP_KEY_CAPS_LOCK;
    case VK_NUMLOCK:           return BSP_KEY_NUM_LOCK;
    case VK_SCROLL:            return BSP_KEY_SCROLL_LOCK;
    case VK_SNAPSHOT:          return BSP_KEY_PRINT_SCREEN;
    case VK_PAUSE:             return BSP_KEY_PAUSE;
    case VK_APPS:              return BSP_KEY_CONTEXT_MENU;

    case VK_BACK:              return BSP_KEY_BACKSPACE;
    case VK_TAB:               return BSP_KEY_TAB;
    case VK_RETURN:            return BSP_KEY_ENTER;
    case VK_ESCAPE:            return BSP_KEY_ESCAPE;
    case VK_SPACE:             return BSP_KEY_SPACE;
    case VK_PRIOR:             return BSP_KEY_PAGE_UP;
    case VK_NEXT:              return BSP_KEY_PAGE_DOWN;
    case VK_END:               return BSP_KEY_END;
    case VK_HOME:              return BSP_KEY_HOME;
    case VK_LEFT:              return BSP_KEY_LEFT;
    case VK_UP:                return BSP_KEY_UP;
    case VK_RIGHT:             return BSP_KEY_RIGHT;
    case VK_DOWN:              return BSP_KEY_DOWN;
    case VK_INSERT:            return BSP_KEY_INSERT;
    case VK_DELETE:            return BSP_KEY_DELETE;

    case VK_F1:                return BSP_KEY_F1;
    case VK_F2:                return BSP_KEY_F2;
    case VK_F3:                return BSP_KEY_F3;
    case VK_F4:                return BSP_KEY_F4;
    case VK_F5:                return BSP_KEY_F5;
    case VK_F6:                return BSP_KEY_F6;
    case VK_F7:                return BSP_KEY_F7;
    case VK_F8:                return BSP_KEY_F8;
    case VK_F9:                return BSP_KEY_F9;
    case VK_F10:               return BSP_KEY_F10;
    case VK_F11:               return BSP_KEY_F11;
    case VK_F12:               return BSP_KEY_F12;
    case VK_F13:               return BSP_KEY_F13;
    case VK_F14:               return BSP_KEY_F14;
    case VK_F15:               return BSP_KEY_F15;
    case VK_F16:               return BSP_KEY_F16;
    case VK_F17:               return BSP_KEY_F17;
    case VK_F18:               return BSP_KEY_F18;
    case VK_F19:               return BSP_KEY_F19;
    case VK_F20:               return BSP_KEY_F20;
    case VK_F21:               return BSP_KEY_F21;
    case VK_F22:               return BSP_KEY_F22;
    case VK_F23:               return BSP_KEY_F23;
    case VK_F24:               return BSP_KEY_F24;

    case '0':                  return BSP_KEY_DIGIT0;
    case '1':                  return BSP_KEY_DIGIT1;
    case '2':                  return BSP_KEY_DIGIT2;
    case '3':                  return BSP_KEY_DIGIT3;
    case '4':                  return BSP_KEY_DIGIT4;
    case '5':                  return BSP_KEY_DIGIT5;
    case '6':                  return BSP_KEY_DIGIT6;
    case '7':                  return BSP_KEY_DIGIT7;
    case '8':                  return BSP_KEY_DIGIT8;
    case '9':                  return BSP_KEY_DIGIT9;
    case 'A':                  return BSP_KEY_A;
    case 'B':                  return BSP_KEY_B;
    case 'C':                  return BSP_KEY_C;
    case 'D':                  return BSP_KEY_D;
    case 'E':                  return BSP_KEY_E;
    case 'F':                  return BSP_KEY_F;
    case 'G':                  return BSP_KEY_G;
    case 'H':                  return BSP_KEY_H;
    case 'I':                  return BSP_KEY_I;
    case 'J':                  return BSP_KEY_J;
    case 'K':                  return BSP_KEY_K;
    case 'L':                  return BSP_KEY_L;
    case 'M':                  return BSP_KEY_M;
    case 'N':                  return BSP_KEY_N;
    case 'O':                  return BSP_KEY_O;
    case 'P':                  return BSP_KEY_P;
    case 'Q':                  return BSP_KEY_Q;
    case 'R':                  return BSP_KEY_R;
    case 'S':                  return BSP_KEY_S;
    case 'T':                  return BSP_KEY_T;
    case 'U':                  return BSP_KEY_U;
    case 'V':                  return BSP_KEY_V;
    case 'W':                  return BSP_KEY_W;
    case 'X':                  return BSP_KEY_X;
    case 'Y':                  return BSP_KEY_Y;
    case 'Z':                  return BSP_KEY_Z;

    case VK_NUMPAD0:           return BSP_KEY_KP0;
    case VK_NUMPAD1:           return BSP_KEY_KP1;
    case VK_NUMPAD2:           return BSP_KEY_KP2;
    case VK_NUMPAD3:           return BSP_KEY_KP3;
    case VK_NUMPAD4:           return BSP_KEY_KP4;
    case VK_NUMPAD5:           return BSP_KEY_KP5;
    case VK_NUMPAD6:           return BSP_KEY_KP6;
    case VK_NUMPAD7:           return BSP_KEY_KP7;
    case VK_NUMPAD8:           return BSP_KEY_KP8;
    case VK_NUMPAD9:           return BSP_KEY_KP9;
    case VK_MULTIPLY:          return BSP_KEY_KP_MULTIPLY;
    case VK_ADD:               return BSP_KEY_KP_ADD;
    case VK_SEPARATOR:         return BSP_KEY_KP_SEPARATOR;
    case VK_SUBTRACT:          return BSP_KEY_KP_SUBTRACT;
    case VK_DECIMAL:           return BSP_KEY_KP_DECIMAL;
    case VK_DIVIDE:            return BSP_KEY_KP_DIVIDE;

    case VK_OEM_1:             return BSP_KEY_SEMICOLON;
    case VK_OEM_PLUS:          return BSP_KEY_EQUAL;
    case VK_OEM_COMMA:         return BSP_KEY_COMMA;
    case VK_OEM_MINUS:         return BSP_KEY_MINUS;
    case VK_OEM_PERIOD:        return BSP_KEY_PERIOD;
    case VK_OEM_2:             return BSP_KEY_SLASH;
    case VK_OEM_3:             return BSP_KEY_GRAVE;
    case VK_OEM_4:             return BSP_KEY_BRACKET_LEFT;
    case VK_OEM_5:             return BSP_KEY_BACKSLASH;
    case VK_OEM_6:             return BSP_KEY_BRACKET_RIGHT;
    case VK_OEM_7:             return BSP_KEY_QUOTE;
    case VK_OEM_102:           return BSP_KEY_ISO_BACKSLASH;

    case VK_VOLUME_MUTE:       return BSP_KEY_VOLUME_MUTE;
    case VK_VOLUME_DOWN:       return BSP_KEY_VOLUME_DOWN;
    case VK_VOLUME_UP:         return BSP_KEY_VOLUME_UP;
    case VK_MEDIA_NEXT_TRACK:  return BSP_KEY_MEDIA_NEXT;
    case VK_MEDIA_PREV_TRACK:  return BSP_KEY_MEDIA_PREV;
    case VK_MEDIA_STOP:        return BSP_KEY_MEDIA_STOP;
    case VK_MEDIA_PLAY_PAUSE:  return BSP_KEY_MEDIA_PLAY_PAUSE;

    case VK_BROWSER_BACK:      return BSP_KEY_BROWSER_BACK;
    case VK_BROWSER_FORWARD:   return BSP_KEY_BROWSER_FORWARD;
    case VK_BROWSER_REFRESH:   return BSP_KEY_BROWSER_REFRESH;
    case VK_BROWSER_STOP:      return BSP_KEY_BROWSER_STOP;
    case VK_BROWSER_SEARCH:    return BSP_KEY_BROWSER_SEARCH;
    case VK_BROWSER_FAVORITES: return BSP_KEY_BROWSER_FAVORITES;
    case VK_BROWSER_HOME:      return BSP_KEY_BROWSER_HOME;

    case VK_LAUNCH_MAIL:         return BSP_KEY_LAUNCH_MAIL;
    case VK_LAUNCH_MEDIA_SELECT: return BSP_KEY_LAUNCH_MEDIA;
    case VK_LAUNCH_APP1:         return BSP_KEY_LAUNCH_APP1;
    case VK_LAUNCH_APP2:         return BSP_KEY_LAUNCH_APP2;
    case VK_SLEEP:               return BSP_KEY_SLEEP;

    default:                     return BSP_KEY_NONE;
    }
}

//============================================================================
bool BSP_keyIsModifier(BSP_Key key) {
    switch (key) {
    case BSP_KEY_SHIFT:
    case BSP_KEY_CONTROL:
    case BSP_KEY_ALT:
    case BSP_KEY_META:
        return true;

    default:
        return false;
    }
}

//............................................................................
bool BSP_keyIsRepeatable(BSP_Key key) {
    switch (key) {
    case BSP_KEY_SHIFT:
    case BSP_KEY_CONTROL:
    case BSP_KEY_ALT:
    case BSP_KEY_META:
    case BSP_KEY_CAPS_LOCK:
    case BSP_KEY_NUM_LOCK:
    case BSP_KEY_SCROLL_LOCK:
    case BSP_KEY_PRINT_SCREEN:
    case BSP_KEY_PAUSE:
    case BSP_KEY_CONTEXT_MENU:

    case BSP_KEY_VOLUME_MUTE:
    case BSP_KEY_VOLUME_DOWN:
    case BSP_KEY_VOLUME_UP:
    case BSP_KEY_MEDIA_NEXT:
    case BSP_KEY_MEDIA_PREV:
    case BSP_KEY_MEDIA_STOP:
    case BSP_KEY_MEDIA_PLAY_PAUSE:
    case BSP_KEY_BROWSER_BACK:
    case BSP_KEY_BROWSER_FORWARD:
    case BSP_KEY_BROWSER_REFRESH:
    case BSP_KEY_BROWSER_STOP:
    case BSP_KEY_BROWSER_SEARCH:
    case BSP_KEY_BROWSER_FAVORITES:
    case BSP_KEY_BROWSER_HOME:
    case BSP_KEY_LAUNCH_MAIL:
    case BSP_KEY_LAUNCH_MEDIA:
    case BSP_KEY_LAUNCH_APP1:
    case BSP_KEY_LAUNCH_APP2:
    case BSP_KEY_SLEEP:
        return false;

    default:
        return true;
    }
}
