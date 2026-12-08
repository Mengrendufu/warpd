//============================================================================
#include <windows.h>
#include <stdbool.h>

#include "bsp_keys.h"

//============================================================================
unsigned char BSP_isRepeatKeys(unsigned char vk) {
    switch (vk) {
    case BSP_VK_SHIFT:
    case BSP_VK_CONTROL:
    case BSP_VK_ALT:
    case BSP_VK_LSHIFT:
    case BSP_VK_RSHIFT:
    case BSP_VK_LCONTROL:
    case BSP_VK_RCONTROL:
    case BSP_VK_LALT:
    case BSP_VK_RALT:
    case BSP_VK_LMETA:
    case BSP_VK_RMETA:
    case BSP_VK_CAPITAL:
    case BSP_VK_NUMLOCK:
    case BSP_VK_SCROLL:
    case BSP_VK_SNAPSHOT:
    case BSP_VK_PAUSE:
    case BSP_VK_APPS:
    case BSP_VK_VOLUME_MUTE:
    case BSP_VK_VOLUME_DOWN:
    case BSP_VK_VOLUME_UP:
    case BSP_VK_MEDIA_NEXT_TRACK:
    case BSP_VK_MEDIA_PREV_TRACK:
    case BSP_VK_MEDIA_STOP:
    case BSP_VK_MEDIA_PLAY_PAUSE:
    case BSP_VK_BROWSER_BACK:
    case BSP_VK_BROWSER_FORWARD:
    case BSP_VK_BROWSER_REFRESH:
    case BSP_VK_BROWSER_STOP:
    case BSP_VK_BROWSER_SEARCH:
    case BSP_VK_BROWSER_FAVORITES:
    case BSP_VK_BROWSER_HOME:
    case BSP_VK_LAUNCH_MAIL:
    case BSP_VK_LAUNCH_MEDIA_SELECT:
    case BSP_VK_LAUNCH_APP1:
    case BSP_VK_LAUNCH_APP2:
    case BSP_VK_SLEEP:
        return 0;

    default:
        return 1;
    }
}

//============================================================================
unsigned char BSP_isModifierKey(unsigned char vk) {
    switch (vk) {
    case VK_LSHIFT:   return BSP_MOD_LSHIFT;
    case VK_RSHIFT:   return BSP_MOD_RSHIFT;
    case VK_LCONTROL: return BSP_MOD_LCONTROL;
    case VK_RCONTROL: return BSP_MOD_RCONTROL;
    case VK_LMENU:    return BSP_MOD_LALT;
    case VK_RMENU:    return BSP_MOD_RALT;
    case VK_LWIN:     return BSP_MOD_LMETA;
    case VK_RWIN:     return BSP_MOD_RMETA;
    default:          return BSP_MOD_NONE;
    }
}

//============================================================================
unsigned char BSP_keyTransition(unsigned int wparam) {
    switch (wparam) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        return BSP_KEY_DOWN;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        return BSP_KEY_UP;

    default:
        return BSP_KEY_NONE;
    }
}
