//============================================================================
#include <windows.h>
#include <string.h>

#include "sst.h"
#include "sm_port.h"
#include "dbc_assert.h"
#include "bsp_keys.h"
#include "bsp_mouse.h"
#include "draw.h"

DBC_MODULE_NAME("draw")

//============================================================================
#define DRAW_MAX_SCREENS 8U
#define DRAW_MAX_HINTS 128U
#define DRAW_QUEUE_LEN 64U

// Two washes, one per cell parity: neighbours differ, so a cell reads as a cell
// even where the separator is one pixel wide. Mid-tone, so the same wash is a
// tint on a light desktop and on a dark one; the desktop still shows through.
#define DRAW_TILE_A_R 110U
#define DRAW_TILE_A_G 135U
#define DRAW_TILE_A_B 165U
#define DRAW_TILE_B_R 165U
#define DRAW_TILE_B_G 135U
#define DRAW_TILE_B_B 110U

#define DRAW_TILE_ALPHA_L1 24U
#define DRAW_TILE_ALPHA_L2 36U
#define DRAW_TILE_ALPHA_L3 44U
// The glyphs are drawn white and then tinted during the premultiply pass, so
// the coverage comes from the luminance and the colour is decided here.
#define DRAW_TEXT_R 255U
#define DRAW_TEXT_G 210U
#define DRAW_TEXT_B 96U
#define DRAW_TEXT_LUMA_MIN 40U     // glyph pixels are this much brighter
#define DRAW_TEXT_SHADOW_A 200U    // the dark rim that carries light desktops
#define DRAW_TEXT_SHADOW_PREVIEW 130U
// Priority is expressed by alpha alone: the floor you act on is bright, the
// floor it previews is faint. A dark rim around both keeps the shape readable
// when the desktop behind them is white.
#define DRAW_TEXT_ALPHA_L1 150U
#define DRAW_TEXT_ALPHA_L2 220U
#define DRAW_TEXT_ALPHA_L3 220U
#define DRAW_TEXT_ALPHA_PREVIEW 120U
#define DRAW_TEXT_RIM_L1 2         // big letters take a two-pixel rim
#define DRAW_TEXT_RIM 1

// The separators alternate between a cool light line and a dark line, so every
// internal boundary has one of each and stays visible on any desktop.
#define DRAW_GRID_LIGHT_R 215U
#define DRAW_GRID_LIGHT_G 235U
#define DRAW_GRID_LIGHT_B 255U
#define DRAW_GRID_DARK_R 12U
#define DRAW_GRID_DARK_G 16U
#define DRAW_GRID_DARK_B 24U
#define DRAW_GRID_ALPHA 200U
#define DRAW_GRID_W_L1 2           // level 1: big cells, a visible border
#define DRAW_GRID_W_L2 1           // level 2: small cells, a hairline
#define DRAW_SUBGRID_R 170U        // the preview lattice of the next level
#define DRAW_SUBGRID_G 185U
#define DRAW_SUBGRID_B 205U
#define DRAW_SUBGRID_ALPHA 90U

// The alphabet is the keyboard itself: three rows of ten, so the grid the user
// sees on screen is the grid under their hands.
#define DRAW_KEY_ROWS 3U
#define DRAW_KEY_COLS 10U

// Level 3 is the corner of that same keyboard: nine keys, three by three.
#define DRAW_LEVEL3_GRID 3U

static char const s_corner[DRAW_LEVEL3_GRID][DRAW_LEVEL3_GRID] = {
    { 'q', 'w', 'e' },
    { 'a', 's', 'd' },
    { 'z', 'x', 'c' }
};

static char const s_keys[DRAW_KEY_ROWS][DRAW_KEY_COLS] = {
    { 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p' },
    { 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';' },
    { 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/' }
};

// Level 2 lays the keyboard on its side with the bottom row first, so the
// columns read zxcv | asdf | qwerty from left to right: after the rotation the
// hand still moves left to right over the same fingers.
static char Draw_level2Key(uint8_t const col, uint8_t const row) {
    return s_keys[(uint8_t)(((uint8_t)DRAW_KEY_ROWS - 1U) - col)][row];
}

typedef struct {
    int x;
    int y;
    int w;
    int h;
    uint8_t parity;
    char label[4];
} DrawHint;

typedef enum {
    DRAW_PHASE_HIDDEN = 0,
    DRAW_PHASE_LEVEL1,
    DRAW_PHASE_LEVEL2,
    DRAW_PHASE_LEVEL3
} DrawPhase;

typedef enum {
    DRAW_SIG_ENTER = 0,
    DRAW_SIG_KEY,
    DRAW_SIG_LEAVE
} DrawSig;

typedef struct {
    uint8_t sig;
    uint8_t code;
    uint8_t pressed;
} DrawCmd;

typedef struct {
    HWND wnd;
    HDC dc;
    HDC memDc;      // the surface that is actually painted and blended
    HBITMAP bmp;
    HBITMAP oldBmp;
    uint32_t * bits; // 32bpp top-down, premultiplied ARGB
    HDC scratchDc;  // glyph coverage is measured here, never on the screen
    HBITMAP scratchBmp;
    HBITMAP scratchOldBmp;
    uint32_t * scratchBits;
    int x;
    int y;
    int w;
    int h;
} DrawScreen;

//============================================================================
static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static HANDLE s_ready;
static HANDLE s_thread;
static volatile LONG s_stop;

static DrawCmd s_queue[DRAW_QUEUE_LEN];
static uint16_t s_head;
static uint16_t s_tail;

// Sunk by the application: this thread reports the finished selection without
// knowing who listens.
static Draw_Vtbl s_vtbl;

static DrawScreen s_screens[DRAW_MAX_SCREENS];
static size_t s_nScreens;

// Draw-side state: the topology never leaves this thread.
static DrawPhase s_state;
static bool s_visible;
static DrawHint s_hints[DRAW_MAX_HINTS]; // the level the user is acting on
static uint16_t s_nHints;

static HFONT s_fontLarge;   // one label filling a level-1 cell
static HFONT s_fontSmall;   // one label filling a level-2 cell
static HFONT s_fontTiny;    // one label filling a level-3 cell

//============================================================================
// ShowWindow invalidates the window, so only touch it when visibility really
// changes; otherwise every drain would kick off another paint round.
static void Draw_setVisible(bool const show) {
    size_t i;

    if (s_visible == show) {
        return;
    }
    s_visible = show;

    for (i = 0; i < s_nScreens; ++i) {
        (void)ShowWindow(s_screens[i].wnd, show ? SW_SHOWNOACTIVATE : SW_HIDE);
    }
}

// One premultiplied pixel of a given grey at the given alpha.
static uint32_t Draw_pixel(uint8_t const r, uint8_t const g, uint8_t const b,
                           uint8_t const alpha) {
    uint32_t const pr = ((uint32_t)r * (uint32_t)alpha) / 255U;
    uint32_t const pg = ((uint32_t)g * (uint32_t)alpha) / 255U;
    uint32_t const pb = ((uint32_t)b * (uint32_t)alpha) / 255U;

    return pr | (pg << 8) | (pb << 16) | ((uint32_t)alpha << 24);
}

static int Draw_clamp(int const v, int const lo, int const hi) {
    if (v < lo) {
        return lo;
    } else if (v > hi) {
        return hi;
    } else {
        return v;
    }
}

static void Draw_span(uint32_t * const bits, int const stride, int const scrW,
                      int const scrH, int const y, int const x0, int const x1,
                      uint32_t const px) {
    int const left = Draw_clamp(x0, 0, scrW);
    int const right = Draw_clamp(x1, 0, scrW);
    uint32_t * row;
    int x;

    if ((y < 0) || (y >= scrH) || (right <= left)) {
        return;
    }

    row = bits + ((size_t)y * (size_t)stride);
    for (x = left; x < right; ++x) {
        row[x] = px;
    }
}

// A border inside the rect: the grid is what tells the user which cell a label
// belongs to, so it is drawn as part of the cell, not on top of its neighbour.
static void Draw_strokeRect(uint32_t * const bits, int const stride,
                            int const scrW, int const scrH,
                            RECT const * const r, int const t,
                            uint32_t const px) {
    int i;

    for (i = 0; i < t; ++i) {
        Draw_span(bits, stride, scrW, scrH, r->top + i, r->left, r->right, px);
        Draw_span(bits, stride, scrW, scrH, (r->bottom - 1) - i, r->left,
                  r->right, px);
    }
    for (i = 0; i < t; ++i) {
        int y;

        for (y = r->top; y < r->bottom; ++y) {
            Draw_span(bits, stride, scrW, scrH, y, r->left + i, r->left + i + 1,
                      px);
            Draw_span(bits, stride, scrW, scrH, y, (r->right - 1) - i,
                      r->right - i, px);
        }
    }
}


// One source-over blend into a premultiplied ARGB pixel.
static void Draw_blendPixel(uint32_t * const dst, uint32_t const cr,
                            uint32_t const cg, uint32_t const cb,
                            uint32_t const a) {
    if (a > 0U) {
        uint32_t const inv = 255U - a;
        uint32_t const d = *dst;
        uint32_t const r = ((cr * a) / 255U) + (((d & 0xFFU) * inv) / 255U);
        uint32_t const g = ((cg * a) / 255U)
                           + ((((d >> 8) & 0xFFU) * inv) / 255U);
        uint32_t const b = ((cb * a) / 255U)
                           + ((((d >> 16) & 0xFFU) * inv) / 255U);
        uint32_t const oa = a + ((((d >> 24) & 0xFFU) * inv) / 255U);

        *dst = r | (g << 8) | (b << 16) | (oa << 24);
    }
}

// One character, centred in the cell: a translucent fill inside its coverage and
// an optional dark rim just outside it. The coverage is measured on a cleared
// scratch surface, because GDI mixes the glyph into its destination and would
// otherwise destroy the pixels it has to be blended with. The rim is built from
// the same coverage and never drawn under the fill, so it stays an outline and
// the desktop still reads through the letters.
static void Draw_glyphOver(DrawScreen const * const scr, HFONT const font,
                           RECT const * const cell, char const c,
                           uint8_t const cr, uint8_t const cg,
                           uint8_t const cb, uint8_t const scale,
                           uint8_t const rimAlpha, int const rim) {
    static int const ox[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
    static int const oy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
    HGDIOBJ const oldFont = SelectObject(scr->scratchDc, font);
    SIZE sz;
    int left;
    int right;
    int top;
    int bottom;
    int xLeft;
    int xRight;
    int xTop;
    int xBottom;
    int x;
    int y;
    int k;
    int r;

    (void)GetTextExtentPoint32A(scr->scratchDc, &c, 1, &sz);

    left = Draw_clamp(cell->left + (((cell->right - cell->left) - (int)sz.cx) / 2),
                      0, scr->w);
    right = Draw_clamp(left + (int)sz.cx, 0, scr->w);
    top = Draw_clamp(cell->top + (((cell->bottom - cell->top) - (int)sz.cy) / 2),
                     0, scr->h);
    bottom = Draw_clamp(top + (int)sz.cy, 0, scr->h);

    xLeft = Draw_clamp(left - rim, 0, scr->w);
    xRight = Draw_clamp(right + rim, 0, scr->w);
    xTop = Draw_clamp(top - rim, 0, scr->h);
    xBottom = Draw_clamp(bottom + rim, 0, scr->h);

    if ((right > left) && (bottom > top)) {
        int const tx = cell->left
                       + (((cell->right - cell->left) - (int)sz.cx) / 2);
        int const ty = cell->top
                       + (((cell->bottom - cell->top) - (int)sz.cy) / 2);

        // Clear the rim-wide margin too: the outline reads the coverage around
        // a pixel and must see zero past the glyph, not an older label.
        for (y = xTop; y < xBottom; ++y) {
            (void)memset(scr->scratchBits + ((size_t)y * (size_t)scr->w) + xLeft,
                         0, (size_t)(xRight - xLeft) * sizeof(uint32_t));
        }

        (void)TextOutA(scr->scratchDc, tx, ty, &c, 1);

        for (y = xTop; y < xBottom; ++y) {
            uint32_t * const dst = scr->bits + ((size_t)y * (size_t)scr->w);
            uint32_t const * const cov =
                scr->scratchBits + ((size_t)y * (size_t)scr->w);

            for (x = xLeft; x < xRight; ++x) {
                uint32_t const c0 = cov[x] & 0xFFU;

                if (c0 > (uint32_t)DRAW_TEXT_LUMA_MIN) {
                    // Inside the glyph: the fill is the only layer, so the
                    // desktop stays visible through it.
                    Draw_blendPixel(&dst[x], cr, cg, cb,
                                    (c0 * (uint32_t)scale) / 255U);
                } else if (rim > 0) {
                    // Outside the glyph: take the brightest coverage within the
                    // rim. The fill is not underneath, so this is an outline.
                    uint32_t outline = 0U;

                    for (r = 1; r <= rim; ++r) {
                        for (k = 0; k < 8; ++k) {
                            int const nx = x + (ox[k] * r);
                            int const ny = y + (oy[k] * r);

                            if ((nx >= xLeft) && (nx < xRight) &&
                                (ny >= xTop) && (ny < xBottom)) {
                                uint32_t const nv =
                                    scr->scratchBits[(size_t)ny * (size_t)scr->w
                                                     + (size_t)nx] & 0xFFU;

                                if (nv > outline) {
                                    outline = nv;
                                }
                            }
                        }
                    }

                    if (outline > (uint32_t)DRAW_TEXT_LUMA_MIN) {
                        Draw_blendPixel(&dst[x], 0U, 0U, 0U,
                                        (outline * (uint32_t)rimAlpha) / 255U);
                    }
                }
            }
        }
    }

    (void)SelectObject(scr->scratchDc, oldFont);
}

static void Draw_strokeLattice(DrawScreen const * const scr,
                               RECT const * const cell, uint8_t const cols,
                               uint8_t const rows, uint32_t const px) {
    int const w = cell->right - cell->left;
    int const h = cell->bottom - cell->top;
    int k;

    for (k = 1; k < (int)cols; ++k) {
        int const x = cell->left + ((w * k) / (int)cols);
        int y;

        for (y = cell->top; y < cell->bottom; ++y) {
            Draw_span(scr->bits, scr->w, scr->w, scr->h, y, x, x + 1, px);
        }
    }
    for (k = 1; k < (int)rows; ++k) {
        int const y = cell->top + ((h * k) / (int)rows);

        Draw_span(scr->bits, scr->w, scr->w, scr->h, y, cell->left, cell->right,
                  px);
    }
}

// A level-1 cell previews the second floor: the same 3x10 divisions the build
// uses, plus the characters those cells will carry.
static void Draw_previewLevel2(DrawScreen const * const scr,
                               RECT const * const cell, uint32_t const px) {
    int const w = cell->right - cell->left;
    int const h = cell->bottom - cell->top;
    uint8_t row;
    uint8_t col;

    Draw_strokeLattice(scr, cell, (uint8_t)DRAW_KEY_ROWS,
                       (uint8_t)DRAW_KEY_COLS, px);

    for (row = 0U; row < DRAW_KEY_COLS; ++row) {
        for (col = 0U; col < DRAW_KEY_ROWS; ++col) {
            RECT r;

            r.left = cell->left + (((int)col * w) / (int)DRAW_KEY_ROWS);
            r.right = cell->left + ((((int)col + 1) * w) / (int)DRAW_KEY_ROWS);
            r.top = cell->top + (((int)row * h) / (int)DRAW_KEY_COLS);
            r.bottom = cell->top + ((((int)row + 1) * h) / (int)DRAW_KEY_COLS);

            Draw_glyphOver(scr, s_fontSmall, &r, Draw_level2Key(col, row),
                           (uint8_t)DRAW_TEXT_R, (uint8_t)DRAW_TEXT_G,
                           (uint8_t)DRAW_TEXT_B,
                           (uint8_t)DRAW_TEXT_ALPHA_PREVIEW,
                           (uint8_t)DRAW_TEXT_SHADOW_PREVIEW, DRAW_TEXT_RIM);
        }
    }
}


// Fills a clipped rectangle one scanline at a time: a level-1 tile is a big
// area and a per-pixel loop would be the only thing this thread ever did.
static void Draw_fillTile(uint32_t * const bits, int const stride,
                          int const scrW, int const scrH, RECT const * const r,
                          uint32_t const px) {
    int const left = Draw_clamp(r->left, 0, scrW);
    int const right = Draw_clamp(r->right, 0, scrW);
    int const top = Draw_clamp(r->top, 0, scrH);
    int const bottom = Draw_clamp(r->bottom, 0, scrH);
    size_t const n = (size_t)(right - left) * sizeof(uint32_t);
    uint32_t * const first = bits + ((size_t)top * (size_t)stride);
    int x;
    int y;

    if (n == 0U) {
        return;
    }

    for (x = left; x < right; ++x) {
        first[x] = px;
    }
    for (y = top + 1; y < bottom; ++y) {
        (void)memcpy(bits + ((size_t)y * (size_t)stride) + left,
                     first + left, n);
    }
}

// Turns whatever GDI wrote inside the glyph box into premultiplied white, using
// the luminance as the alpha. Nothing outside that box is touched, so the tile
// underneath keeps its own translucency.

static void Draw_present(DrawScreen const * const scr) {
    POINT dst;
    POINT src;
    SIZE size;
    BLENDFUNCTION blend;

    dst.x = scr->x;
    dst.y = scr->y;
    src.x = 0;
    src.y = 0;
    size.cx = scr->w;
    size.cy = scr->h;
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0U;
    blend.SourceConstantAlpha = 255U;
    blend.AlphaFormat = AC_SRC_ALPHA;

    DBC_ALLEGE(137, UpdateLayeredWindow(scr->wnd, NULL, &dst, &size, scr->memDc,
                                        &src, 0U, &blend, ULW_ALPHA) != 0);
}

static void Draw_paintScreen(DrawScreen const * const scr) {
    uint8_t alpha;
    uint8_t textAlpha;
    uint8_t shadowAlpha;
    int rim;
    HFONT font;
    uint32_t pxA;
    uint32_t pxB;
    uint32_t const gridLightPx = Draw_pixel((uint8_t)DRAW_GRID_LIGHT_R,
                                            (uint8_t)DRAW_GRID_LIGHT_G,
                                            (uint8_t)DRAW_GRID_LIGHT_B,
                                            (uint8_t)DRAW_GRID_ALPHA);
    uint32_t const gridDarkPx = Draw_pixel((uint8_t)DRAW_GRID_DARK_R,
                                           (uint8_t)DRAW_GRID_DARK_G,
                                           (uint8_t)DRAW_GRID_DARK_B,
                                           (uint8_t)DRAW_GRID_ALPHA);
    uint32_t const subPx = Draw_pixel((uint8_t)DRAW_SUBGRID_R,
                                      (uint8_t)DRAW_SUBGRID_G,
                                      (uint8_t)DRAW_SUBGRID_B,
                                      (uint8_t)DRAW_SUBGRID_ALPHA);
    size_t i;

    (void)memset(scr->bits, 0,
                 (size_t)scr->w * (size_t)scr->h * sizeof(uint32_t));

    // Every floor is skinned and lettered at its own alpha; nothing is opaque,
    // the screen underneath always reads through.
    switch (s_state) {
        case DRAW_PHASE_LEVEL1: {
            alpha = (uint8_t)DRAW_TILE_ALPHA_L1;
            textAlpha = (uint8_t)DRAW_TEXT_ALPHA_L1;
            shadowAlpha = (uint8_t)DRAW_TEXT_SHADOW_A;
            rim = DRAW_TEXT_RIM_L1;
            font = s_fontLarge;
            break;
        }
        case DRAW_PHASE_LEVEL2: {
            alpha = (uint8_t)DRAW_TILE_ALPHA_L2;
            textAlpha = (uint8_t)DRAW_TEXT_ALPHA_L2;
            shadowAlpha = (uint8_t)DRAW_TEXT_SHADOW_A;
            rim = DRAW_TEXT_RIM;
            font = s_fontSmall;
            break;
        }
        case DRAW_PHASE_LEVEL3: {
            alpha = (uint8_t)DRAW_TILE_ALPHA_L3;
            textAlpha = (uint8_t)DRAW_TEXT_ALPHA_L3;
            shadowAlpha = (uint8_t)DRAW_TEXT_SHADOW_A;
            rim = DRAW_TEXT_RIM;
            font = s_fontTiny;
            break;
        }
        default: {
            alpha = (uint8_t)DRAW_TILE_ALPHA_L1;
            textAlpha = (uint8_t)DRAW_TEXT_ALPHA_L1;
            shadowAlpha = (uint8_t)DRAW_TEXT_SHADOW_A;
            rim = DRAW_TEXT_RIM;
            font = s_fontSmall;
            break;
        }
    }

    pxA = Draw_pixel((uint8_t)DRAW_TILE_A_R, (uint8_t)DRAW_TILE_A_G,
                     (uint8_t)DRAW_TILE_A_B, alpha);
    pxB = Draw_pixel((uint8_t)DRAW_TILE_B_R, (uint8_t)DRAW_TILE_B_G,
                     (uint8_t)DRAW_TILE_B_B, alpha);

    for (i = 0U; (s_state != DRAW_PHASE_HIDDEN) && (i < s_nHints); ++i) {
        DrawHint const * const hint = &s_hints[i];
        uint32_t const tilePx = (hint->parity != 0U) ? pxB : pxA;
        uint32_t const gridPx = (hint->parity != 0U) ? gridDarkPx
                                                     : gridLightPx;
        RECT r;

        r.left = hint->x - scr->x;
        r.top = hint->y - scr->y;
        r.right = r.left + hint->w;
        r.bottom = r.top + hint->h;

        if ((r.right <= 0) || (r.bottom <= 0) || (r.left >= scr->w) ||
            (r.top >= scr->h)) {
            continue; // not on this screen
        }

        Draw_fillTile(scr->bits, scr->w, scr->w, scr->h, &r, tilePx);

        if (s_state == DRAW_PHASE_LEVEL1) {
            // The second floor goes underneath: the big glyph covers only its own
            // strokes, so the lattice and the small keys stay readable around it.
            Draw_previewLevel2(scr, &r, subPx);
        }

        Draw_strokeRect(scr->bits, scr->w, scr->w, scr->h, &r,
                        (s_state == DRAW_PHASE_LEVEL1) ? DRAW_GRID_W_L1
                                                       : DRAW_GRID_W_L2,
                        gridPx);

        Draw_glyphOver(scr, font, &r, hint->label[0], (uint8_t)DRAW_TEXT_R,
                       (uint8_t)DRAW_TEXT_G, (uint8_t)DRAW_TEXT_B, textAlpha,
                       shadowAlpha, rim);
    }

    Draw_present(scr);
}

static void Draw_repaintAll(void) {
    size_t i;

    for (i = 0; i < s_nScreens; ++i) {
        Draw_paintScreen(&s_screens[i]);
    }
}

// The overlay stays click-through (WS_EX_TRANSPARENT), so the taskbar keeps
// receiving hover while hint mode is up and its preview flyout -- another
// topmost window -- can be raised above the grid. Raise the grid back to the
// top of the topmost band on every repaint; that is the one moment the mode
// changed and the user is about to look at the new floor.
static void Draw_raiseAll(void) {
    size_t i;

    for (i = 0; i < s_nScreens; ++i) {
        (void)SetWindowPos(s_screens[i].wnd, HWND_TOPMOST, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

//............................................................................
static LRESULT CALLBACK Draw_wndProc(HWND wnd, UINT msg, WPARAM wParam,
                                        LPARAM lParam) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;

        // The surface is handed over by UpdateLayeredWindow, so a paint only has
        // to validate the update region; without that the system keeps posting
        // WM_PAINT and starves the command queue.
        (void)BeginPaint(wnd, &ps);
        (void)EndPaint(wnd, &ps);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wParam, lParam);
}

static BOOL CALLBACK Draw_addScreen(HMONITOR mon, HDC hdc, LPRECT rect,
                                       LPARAM data) {
    DrawScreen * scr;
    HINSTANCE const inst = GetModuleHandleW(NULL);

    (void)mon;
    (void)hdc;
    (void)data;

    DBC_ASSERT(100, s_nScreens < DRAW_MAX_SCREENS);

    scr = &s_screens[s_nScreens];
    scr->x = (int)rect->left;
    scr->y = (int)rect->top;
    scr->w = (int)(rect->right - rect->left);
    scr->h = (int)(rect->bottom - rect->top);

    scr->wnd = CreateWindowExW(
        WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        L"warpd_overlay", L"", WS_POPUP, scr->x, scr->y, scr->w, scr->h, NULL,
        NULL, inst, NULL);
    DBC_ASSERT(110, scr->wnd != NULL);

    scr->dc = GetDC(scr->wnd);
    DBC_ASSERT(130, scr->dc != NULL);

    scr->memDc = CreateCompatibleDC(scr->dc);
    DBC_ASSERT(125, scr->memDc != NULL);

    {
        BITMAPINFO bmi;
        void * bits = NULL;

        (void)memset(&bmi, 0, sizeof bmi);
        bmi.bmiHeader.biSize = (DWORD)sizeof bmi.bmiHeader;
        bmi.bmiHeader.biWidth = scr->w;
        bmi.bmiHeader.biHeight = -scr->h; // top-down
        bmi.bmiHeader.biPlanes = 1U;
        bmi.bmiHeader.biBitCount = 32U;
        bmi.bmiHeader.biCompression = BI_RGB;

        scr->bmp = CreateDIBSection(scr->memDc, &bmi, DIB_RGB_COLORS, &bits,
                                    NULL, 0U);
        DBC_ASSERT(135, scr->bmp != NULL);
        DBC_ASSERT(136, bits != NULL);
        scr->bits = (uint32_t *)bits;
    }

    scr->oldBmp = SelectObject(scr->memDc, scr->bmp);

    scr->scratchDc = CreateCompatibleDC(scr->dc);
    DBC_ASSERT(126, scr->scratchDc != NULL);

    {
        BITMAPINFO bmi;
        void * bits = NULL;

        (void)memset(&bmi, 0, sizeof bmi);
        bmi.bmiHeader.biSize = (DWORD)sizeof bmi.bmiHeader;
        bmi.bmiHeader.biWidth = scr->w;
        bmi.bmiHeader.biHeight = -scr->h;
        bmi.bmiHeader.biPlanes = 1U;
        bmi.bmiHeader.biBitCount = 32U;
        bmi.bmiHeader.biCompression = BI_RGB;

        scr->scratchBmp = CreateDIBSection(scr->scratchDc, &bmi, DIB_RGB_COLORS,
                                           &bits, NULL, 0U);
        DBC_ASSERT(138, scr->scratchBmp != NULL);
        DBC_ASSERT(139, bits != NULL);
        scr->scratchBits = (uint32_t *)bits;
    }

    scr->scratchOldBmp = SelectObject(scr->scratchDc, scr->scratchBmp);

    // White on black: the luminance of the scratch is the glyph coverage.
    (void)SetBkMode(scr->scratchDc, TRANSPARENT);
    (void)SetTextColor(scr->scratchDc, RGB(255, 255, 255));

    ++s_nScreens;
    return TRUE;
}

//============================================================================
static void Draw_addHint(int const x, int const y, int const w, int const h,
                         char const c, uint8_t const parity) {
    DrawHint * hint;

    DBC_ASSERT(200, s_nHints < DRAW_MAX_HINTS);

    hint = &s_hints[s_nHints];
    hint->x = x;
    hint->y = y;
    hint->w = w;
    hint->h = h;
    hint->parity = parity;
    hint->label[0] = c;
    hint->label[1] = '\0';

    ++s_nHints;
}

// Fullscreen grid of two-character labels.
static void Draw_buildLevel1(void) {
    int const vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int const vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int const vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int const vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    uint8_t row;
    uint8_t col;

    s_nHints = 0U;

    for (row = 0U; row < DRAW_KEY_ROWS; ++row) {
        int const y0 = vy + (((int)row * vh) / (int)DRAW_KEY_ROWS);
        int const y1 = vy + ((((int)row + 1) * vh) / (int)DRAW_KEY_ROWS);

        for (col = 0U; col < DRAW_KEY_COLS; ++col) {
            int const x0 = vx + (((int)col * vw) / (int)DRAW_KEY_COLS);
            int const x1 = vx + ((((int)col + 1) * vw) / (int)DRAW_KEY_COLS);

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_keys[row][col],
                         (uint8_t)((row + col) & 1U));
        }
    }
}

// Single-character grid around the cell picked on level 1.
static void Draw_buildLevel3(int const x, int const y, int const w,
                             int const h) {
    uint8_t row;
    uint8_t col;

    s_nHints = 0U;

    for (row = 0U; row < DRAW_LEVEL3_GRID; ++row) {
        int const y0 = y + (((int)row * h) / (int)DRAW_LEVEL3_GRID);
        int const y1 = y + ((((int)row + 1) * h) / (int)DRAW_LEVEL3_GRID);

        for (col = 0U; col < DRAW_LEVEL3_GRID; ++col) {
            int const x0 = x + (((int)col * w) / (int)DRAW_LEVEL3_GRID);
            int const x1 = x + ((((int)col + 1) * w) / (int)DRAW_LEVEL3_GRID);

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_corner[row][col],
                         (uint8_t)((row + col) & 1U));
        }
    }
}

static void Draw_buildLevel2(int const x, int const y,
                            int const w, int const h) {
    uint8_t row;
    uint8_t col;

    s_nHints = 0U;

    // The same characters rotated: a keyboard column becomes a row of the
    // refinement grid, so ten rows and three columns fill the picked cell.
    for (row = 0U; row < DRAW_KEY_COLS; ++row) {
        int const y0 = y + (((int)row * h) / (int)DRAW_KEY_COLS);
        int const y1 = y + ((((int)row + 1) * h) / (int)DRAW_KEY_COLS);

        for (col = 0U; col < DRAW_KEY_ROWS; ++col) {
            int const x0 = x + (((int)col * w) / (int)DRAW_KEY_ROWS);
            int const x1 = x + ((((int)col + 1) * w) / (int)DRAW_KEY_ROWS);

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, Draw_level2Key(col, row),
                         (uint8_t)((row + col) & 1U));
        }
    }
}



//............................................................................
// Reports completion through the sink. The jump itself has already happened
// here: the side that owns the coordinates performs the positioning.
static void Draw_reportDone(void) {
    DBC_REQUIRE(92, s_vtbl.hintDone != (Draw_Sink_HintDone)0);
    (*s_vtbl.hintDone)();
}

static void Draw_doEnter(void) {
    Draw_buildLevel1();
    s_state = DRAW_PHASE_LEVEL1;
    Draw_setVisible(true);
}

static void Draw_doLeave(void) {
    s_state = DRAW_PHASE_HIDDEN;
    s_nHints = 0U;
    Draw_setVisible(false);
}

static char Draw_charOf(uint8_t const keyCode) {
    char c;

    if ((keyCode >= (uint8_t)BSP_KEY_A) && (keyCode <= (uint8_t)BSP_KEY_Z)) {
        c = (char)('a' + (keyCode - (uint8_t)BSP_KEY_A));
    } else {
        switch (keyCode) {
            case BSP_KEY_SEMICOLON: {
                c = ';';
                break;
            }
            case BSP_KEY_COMMA: {
                c = ',';
                break;
            }
            case BSP_KEY_PERIOD: {
                c = '.';
                break;
            }
            case BSP_KEY_SLASH: {
                c = '/';
                break;
            }
            default: {
                c = '\0';
                break;
            }
        }
    }

    return c;
}

static void Draw_doKey(uint8_t const keyCode, uint8_t const pressed) {
    char const c = Draw_charOf(keyCode);
    uint16_t i;

    if ((pressed == 0U) || (c == '\0') || (s_state == DRAW_PHASE_HIDDEN)) {
        return;
    }

    for (i = 0U; i < s_nHints; ++i) {
        if (s_hints[i].label[0] != c) {
            continue;
        }

        switch (s_state) {
            case DRAW_PHASE_LEVEL1: {
                DrawHint const cell = s_hints[i];

                // Refine inside the picked cell; the rebuild overwrites s_hints,
                // so the cell is copied out first.
                Draw_buildLevel2(cell.x, cell.y, cell.w, cell.h);
                s_state = DRAW_PHASE_LEVEL2;
                return;
            }
            case DRAW_PHASE_LEVEL2: {
                DrawHint const cell = s_hints[i];

                Draw_buildLevel3(cell.x, cell.y, cell.w, cell.h);
                s_state = DRAW_PHASE_LEVEL3;
                return;
            }
            case DRAW_PHASE_LEVEL3: {
                // This is the final point.
                BSP_mouseMoveTo(s_hints[i].x + (s_hints[i].w / 2),
                                s_hints[i].y + (s_hints[i].h / 2));
                Draw_doLeave();
                Draw_reportDone();
                return;
            }
            default: {
                return;
            }
        }
    }
}

//............................................................................
static void Draw_apply(DrawCmd const * const cmd) {
    switch ((DrawSig)cmd->sig) {
        case DRAW_SIG_ENTER: {
            Draw_doEnter();
            break;
        }
        case DRAW_SIG_KEY: {
            Draw_doKey(cmd->code, cmd->pressed);
            break;
        }
        case DRAW_SIG_LEAVE: {
            Draw_doLeave();
            break;
        }
        default: {
            break;
        }
    }
}

static void Draw_drain(void) {
    for (;;) {
        DrawCmd cmd;

        EnterCriticalSection(&s_lock);
        if (s_head == s_tail) {
            LeaveCriticalSection(&s_lock);
            break;
        }
        cmd = s_queue[s_head];
        s_head = (uint16_t)((s_head + 1U) % DRAW_QUEUE_LEN);
        LeaveCriticalSection(&s_lock);

        Draw_apply(&cmd);
    }
}

//............................................................................
static DWORD WINAPI Draw_thread(void *arg) {
    WNDCLASSW wc;
    MSG msg;

    (void)arg;

    (void)memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = (WNDPROC)&Draw_wndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"warpd_overlay";
    DBC_ASSERT(140, RegisterClassW(&wc) != 0U);

    (void)EnumDisplayMonitors(NULL, NULL, &Draw_addScreen, 0);
    DBC_ASSERT(150, s_nScreens > 0U);

    s_state = DRAW_PHASE_HIDDEN;
    (void)SetEvent(s_ready);

    for (;;) {
        DWORD const r = MsgWaitForMultipleObjectsEx(1U, &s_wake, INFINITE,
                                                    QS_ALLINPUT,
                                                    MWMO_INPUTAVAILABLE);

        if (r == WAIT_OBJECT_0) {
            if (s_stop != 0) {
                break;
            }
            Draw_drain();
            Draw_repaintAll();
            if (s_visible) {
                Draw_raiseAll();
            }
        } else if (r == (WAIT_OBJECT_0 + 1U)) {
            while (PeekMessageW(&msg, NULL, 0U, 0U, PM_REMOVE) != 0) {
                (void)TranslateMessage(&msg);
                (void)DispatchMessageW(&msg);
            }
        } else {
            DBC_ERROR(160);
            break;
        }
    }

    Draw_setVisible(false);
    (void)UnregisterClassW(L"warpd_overlay", GetModuleHandleW(NULL));
    return 0U;
}

//============================================================================
void Draw_mountVtbl(Draw_Vtbl const * const vtbl) {
    DBC_REQUIRE(90, vtbl != (Draw_Vtbl const *)0);
    s_vtbl = *vtbl;
}

void Draw_ctor(void) {
    (void)memset(&s_vtbl, 0, sizeof s_vtbl);
}

bool Draw_start(void) {
    s_head = 0U;
    s_tail = 0U;
    s_nScreens = 0U;
    s_nHints = 0U;
    s_state = DRAW_PHASE_HIDDEN;
    s_stop = 0L;

    InitializeCriticalSection(&s_lock);

    {
        // The level-1 glyph should own its cell: take the height the cell allows,
        // then clamp by the width, because a wide screen is not the only shape a
        // monitor comes in.
        int const cellW = GetSystemMetrics(SM_CXVIRTUALSCREEN)
                          / (int)DRAW_KEY_COLS;
        int const cellH = GetSystemMetrics(SM_CYVIRTUALSCREEN)
                          / (int)DRAW_KEY_ROWS;
        int em = (cellH * 7) / 10;
        int const widthLimit = (cellW * 10) / 6;

        if (em > widthLimit) {
            em = widthLimit;
        }
        DBC_ASSERT(198, em > 0);

        s_fontLarge = CreateFontA(-em, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
                                  FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                  DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
        DBC_ASSERT(195, s_fontLarge != NULL);
    }
    s_fontSmall = CreateFontA(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    DBC_ASSERT(196, s_fontSmall != NULL);
    s_fontTiny = CreateFontA(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_TT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    DBC_ASSERT(197, s_fontTiny != NULL);

    s_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    DBC_ASSERT(170, s_wake != NULL);
    s_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    DBC_ASSERT(180, s_ready != NULL);

    s_thread = CreateThread(NULL, 0U, &Draw_thread, NULL, 0U, NULL);
    DBC_ASSERT(190, s_thread != NULL);

    (void)WaitForSingleObject(s_ready, INFINITE);
    return true;
}

void Draw_stop(void) {
    (void)InterlockedExchange(&s_stop, 1L);
    (void)SetEvent(s_wake);
    (void)WaitForSingleObject(s_thread, INFINITE);

    (void)CloseHandle(s_thread);
    (void)CloseHandle(s_ready);
    (void)CloseHandle(s_wake);
    (void)DeleteObject(s_fontLarge);
    (void)DeleteObject(s_fontSmall);
    (void)DeleteObject(s_fontTiny);
    DeleteCriticalSection(&s_lock);
}

//............................................................................
static void Draw_post(uint8_t const sig, uint8_t const code,
                         uint8_t const pressed) {
    uint16_t next;

    EnterCriticalSection(&s_lock);

    next = (uint16_t)((s_tail + 1U) % DRAW_QUEUE_LEN);
    DBC_ASSERT(210, next != s_head); // the queue must not overflow

    s_queue[s_tail].sig = sig;
    s_queue[s_tail].code = code;
    s_queue[s_tail].pressed = pressed;
    s_tail = next;

    LeaveCriticalSection(&s_lock);

    (void)SetEvent(s_wake);
}

bool Draw_hintEnter(void) {
    Draw_post(DRAW_SIG_ENTER, 0U, 0U);
    return true;
}

bool Draw_hintKey(uint8_t const keyCode, uint8_t const pressed) {
    Draw_post(DRAW_SIG_KEY, keyCode, pressed);
    return true;
}

bool Draw_hintLeave(void) {
    Draw_post(DRAW_SIG_LEAVE, 0U, 0U);
    return true;
}
