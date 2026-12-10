//============================================================================
#ifndef BSP_KEYS_H_
#define BSP_KEYS_H_

//============================================================================
typedef enum {
    BSP_KEY_NONE = 0,

    BSP_KEY_LSHIFT,
    BSP_KEY_RSHIFT,
    BSP_KEY_LCONTROL,
    BSP_KEY_RCONTROL,
    BSP_KEY_LALT,
    BSP_KEY_RALT,
    BSP_KEY_LMETA,
    BSP_KEY_RMETA,

    BSP_KEY_CAPS_LOCK,
    BSP_KEY_NUM_LOCK,
    BSP_KEY_SCROLL_LOCK,
    BSP_KEY_PRINT_SCREEN,
    BSP_KEY_PAUSE,
    BSP_KEY_CONTEXT_MENU,

    BSP_KEY_BACKSPACE,
    BSP_KEY_TAB,
    BSP_KEY_ENTER,
    BSP_KEY_ESCAPE,
    BSP_KEY_SPACE,
    BSP_KEY_PAGE_UP,
    BSP_KEY_PAGE_DOWN,
    BSP_KEY_END,
    BSP_KEY_HOME,
    BSP_KEY_LEFT,
    BSP_KEY_UP,
    BSP_KEY_RIGHT,
    BSP_KEY_DOWN,
    BSP_KEY_INSERT,
    BSP_KEY_DELETE,

    BSP_KEY_F1,
    BSP_KEY_F2,
    BSP_KEY_F3,
    BSP_KEY_F4,
    BSP_KEY_F5,
    BSP_KEY_F6,
    BSP_KEY_F7,
    BSP_KEY_F8,
    BSP_KEY_F9,
    BSP_KEY_F10,
    BSP_KEY_F11,
    BSP_KEY_F12,
    BSP_KEY_F13,
    BSP_KEY_F14,
    BSP_KEY_F15,
    BSP_KEY_F16,
    BSP_KEY_F17,
    BSP_KEY_F18,
    BSP_KEY_F19,
    BSP_KEY_F20,
    BSP_KEY_F21,
    BSP_KEY_F22,
    BSP_KEY_F23,
    BSP_KEY_F24,

    BSP_KEY_DIGIT0,
    BSP_KEY_DIGIT1,
    BSP_KEY_DIGIT2,
    BSP_KEY_DIGIT3,
    BSP_KEY_DIGIT4,
    BSP_KEY_DIGIT5,
    BSP_KEY_DIGIT6,
    BSP_KEY_DIGIT7,
    BSP_KEY_DIGIT8,
    BSP_KEY_DIGIT9,
    BSP_KEY_A,
    BSP_KEY_B,
    BSP_KEY_C,
    BSP_KEY_D,
    BSP_KEY_E,
    BSP_KEY_F,
    BSP_KEY_G,
    BSP_KEY_H,
    BSP_KEY_I,
    BSP_KEY_J,
    BSP_KEY_K,
    BSP_KEY_L,
    BSP_KEY_M,
    BSP_KEY_N,
    BSP_KEY_O,
    BSP_KEY_P,
    BSP_KEY_Q,
    BSP_KEY_R,
    BSP_KEY_S,
    BSP_KEY_T,
    BSP_KEY_U,
    BSP_KEY_V,
    BSP_KEY_W,
    BSP_KEY_X,
    BSP_KEY_Y,
    BSP_KEY_Z,

    BSP_KEY_KP0,
    BSP_KEY_KP1,
    BSP_KEY_KP2,
    BSP_KEY_KP3,
    BSP_KEY_KP4,
    BSP_KEY_KP5,
    BSP_KEY_KP6,
    BSP_KEY_KP7,
    BSP_KEY_KP8,
    BSP_KEY_KP9,
    BSP_KEY_KP_MULTIPLY,
    BSP_KEY_KP_ADD,
    BSP_KEY_KP_SEPARATOR,
    BSP_KEY_KP_SUBTRACT,
    BSP_KEY_KP_DECIMAL,
    BSP_KEY_KP_DIVIDE,

    BSP_KEY_SEMICOLON,
    BSP_KEY_EQUAL,
    BSP_KEY_COMMA,
    BSP_KEY_MINUS,
    BSP_KEY_PERIOD,
    BSP_KEY_SLASH,
    BSP_KEY_GRAVE,
    BSP_KEY_BRACKET_LEFT,
    BSP_KEY_BACKSLASH,
    BSP_KEY_BRACKET_RIGHT,
    BSP_KEY_QUOTE,
    BSP_KEY_ISO_BACKSLASH,

    BSP_KEY_VOLUME_MUTE,
    BSP_KEY_VOLUME_DOWN,
    BSP_KEY_VOLUME_UP,
    BSP_KEY_MEDIA_NEXT,
    BSP_KEY_MEDIA_PREV,
    BSP_KEY_MEDIA_STOP,
    BSP_KEY_MEDIA_PLAY_PAUSE,

    BSP_KEY_BROWSER_BACK,
    BSP_KEY_BROWSER_FORWARD,
    BSP_KEY_BROWSER_REFRESH,
    BSP_KEY_BROWSER_STOP,
    BSP_KEY_BROWSER_SEARCH,
    BSP_KEY_BROWSER_FAVORITES,
    BSP_KEY_BROWSER_HOME,

    BSP_KEY_LAUNCH_MAIL,
    BSP_KEY_LAUNCH_MEDIA,
    BSP_KEY_LAUNCH_APP1,
    BSP_KEY_LAUNCH_APP2,
    BSP_KEY_SLEEP,

    BSP_KEY_COUNT
} BSP_Key;

//............................................................................
enum BSP_KeyState {
    BSP_KEY_STATE_UP,
    BSP_KEY_STATE_DOWN,
    BSP_KEY_STATE_ALT_UP,
    BSP_KEY_STATE_ALT_DOWN,

    BSP_KEY_MAX_STATE
};

//............................................................................
BSP_Key BSP_keyFromNative(unsigned int nativeKey);

//............................................................................
bool BSP_keyIsModifier(BSP_Key key);

//============================================================================
#define BSP_KEYS_MAX_CACHE_KEYS 8U

#endif // BSP_KEYS_H_
