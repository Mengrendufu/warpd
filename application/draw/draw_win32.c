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

#define DRAW_TILE_RGB 16U          // near black, so the desktop still reads
#define DRAW_TILE_ALPHA_L1 55U     // level 1: a hint overlay you can see through
#define DRAW_TILE_ALPHA_L2 110U    // level 2: the picked cell is denser
// The glyphs are drawn white and then tinted during the premultiply pass, so
// the coverage comes from the luminance and the colour is decided here.
#define DRAW_TEXT_R 255U
#define DRAW_TEXT_G 206U
#define DRAW_TEXT_B 92U
#define DRAW_TEXT_LUMA_MIN 40U     // glyph pixels are this much brighter
#define DRAW_TEXT_SHADOW_A 200U    // the dark rim that keeps text readable

#define DRAW_GRID_RGB 205U         // the separators: light grey, still see-through
#define DRAW_GRID_ALPHA 175U
#define DRAW_GRID_W_L1 2           // level 1: big cells, a visible border
#define DRAW_GRID_W_L2 1           // level 2: small cells, a hairline
#define DRAW_SUBGRID_ALPHA 60U     // the preview lattice of the next level
#define DRAW_SUBTEXT_ALPHA 90U     // the preview characters of the next level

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

typedef struct {
    int x;
    int y;
    int w;
    int h;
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
static uint32_t Draw_pixel(uint8_t const rgb, uint8_t const alpha) {
    uint32_t const v = ((uint32_t)rgb * (uint32_t)alpha) / 255U;

    return v | (v << 8) | (v << 16) | ((uint32_t)alpha << 24);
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

static void Draw_alphaFromLuma(uint32_t * const bits, int const stride,
                               int const scrW, int const scrH,
                               RECT const * const r, uint8_t const cr,
                               uint8_t const cg, uint8_t const cb,
                               uint8_t const scale);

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

// One character, centred in the cell, tinted and scaled; no rim, the previews
// are meant to stay in the background.
static void Draw_charCentred(DrawScreen const * const scr,
                             RECT const * const cell, char const c,
                             uint8_t const scale) {
    SIZE sz;
    RECT tr;

    (void)GetTextExtentPoint32A(scr->memDc, &c, 1, &sz);

    tr.left = cell->left + (((cell->right - cell->left) - (int)sz.cx) / 2);
    tr.top = cell->top + (((cell->bottom - cell->top) - (int)sz.cy) / 2);
    tr.right = tr.left + (int)sz.cx;
    tr.bottom = tr.top + (int)sz.cy;

    (void)TextOutA(scr->memDc, tr.left, tr.top, &c, 1);
    Draw_alphaFromLuma(scr->bits, scr->w, scr->w, scr->h, &tr,
                       (uint8_t)DRAW_TEXT_R, (uint8_t)DRAW_TEXT_G,
                       (uint8_t)DRAW_TEXT_B, scale);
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

            Draw_charCentred(scr, &r, s_keys[col][row],
                             (uint8_t)DRAW_SUBTEXT_ALPHA);
        }
    }
}

// A level-2 cell previews the third floor. Nine cells inside a 64x36 cell leave
// no room for digits, so only the lattice is shown.
static void Draw_previewLevel3(DrawScreen const * const scr,
                               RECT const * const cell, uint32_t const px) {
    Draw_strokeLattice(scr, cell, (uint8_t)DRAW_LEVEL3_GRID,
                       (uint8_t)DRAW_LEVEL3_GRID, px);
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
static void Draw_alphaFromLuma(uint32_t * const bits, int const stride,
                               int const scrW, int const scrH,
                               RECT const * const r, uint8_t const cr,
                               uint8_t const cg, uint8_t const cb,
                               uint8_t const scale) {
    int const left = Draw_clamp(r->left, 0, scrW);
    int const right = Draw_clamp(r->right, 0, scrW);
    int y;

    for (y = Draw_clamp(r->top, 0, scrH); y < Draw_clamp(r->bottom, 0, scrH);
         ++y) {
        uint32_t * const row = bits + ((size_t)y * (size_t)stride);
        int x;

        for (x = left; x < right; ++x) {
            uint32_t const px = row[x];
            uint32_t const g = px & 0xFFU; // white text: any channel will do

            if (g > (uint32_t)DRAW_TEXT_LUMA_MIN) {
                uint32_t const a = (g * (uint32_t)scale) / 255U;

                if (a > 0U) {
                    // Text is drawn white so its luminance is the coverage; the
                    // colour is applied here, already multiplied by alpha.
                    uint32_t const r = ((uint32_t)cr * a) / 255U;
                    uint32_t const gg = ((uint32_t)cg * a) / 255U;
                    uint32_t const b = ((uint32_t)cb * a) / 255U;

                    row[x] = r | (gg << 8) | (b << 16) | (a << 24);
                }
            }
        }
    }
}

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
    uint8_t const alpha = (s_state == DRAW_PHASE_LEVEL1) ? DRAW_TILE_ALPHA_L1
                                                         : DRAW_TILE_ALPHA_L2;
    uint32_t const px = Draw_pixel(DRAW_TILE_RGB, alpha);
    uint32_t const gridPx = Draw_pixel(DRAW_GRID_RGB, DRAW_GRID_ALPHA);
    uint32_t const subPx = Draw_pixel(DRAW_GRID_RGB, DRAW_SUBGRID_ALPHA);
    HGDIOBJ oldFont = NULL;
    size_t i;

    (void)memset(scr->bits, 0,
                 (size_t)scr->w * (size_t)scr->h * sizeof(uint32_t));

    if (s_state != DRAW_PHASE_HIDDEN) {
        (void)SetBkMode(scr->memDc, TRANSPARENT);
        (void)SetTextColor(scr->memDc, RGB(255, 255, 255));

        oldFont = SelectObject(scr->memDc, s_fontSmall);
    }

    for (i = 0U; (s_state != DRAW_PHASE_HIDDEN) && (i < s_nHints); ++i) {
        DrawHint const * const hint = &s_hints[i];
        RECT r;
        SIZE sz;
        int len;
        int tx;
        int ty;
        RECT tr;

        r.left = hint->x - scr->x;
        r.top = hint->y - scr->y;
        r.right = r.left + hint->w;
        r.bottom = r.top + hint->h;

        if ((r.right <= 0) || (r.bottom <= 0) || (r.left >= scr->w) ||
            (r.top >= scr->h)) {
            continue; // not on this screen
        }

        Draw_fillTile(scr->bits, scr->w, scr->w, scr->h, &r, px);

        if (s_state == DRAW_PHASE_LEVEL1) {
            // Every cell previews the next floor: lattice and characters, both
            // faint, so the two floors stay distinguishable at a glance.
            Draw_previewLevel2(scr, &r, subPx);
        } else if (s_state == DRAW_PHASE_LEVEL2) {
            Draw_previewLevel3(scr, &r, subPx);
        }

        Draw_strokeRect(scr->bits, scr->w, scr->w, scr->h, &r,
                        (s_state == DRAW_PHASE_LEVEL1) ? DRAW_GRID_W_L1
                                                       : DRAW_GRID_W_L2,
                        gridPx);

        if (s_state == DRAW_PHASE_LEVEL1) {
            (void)SelectObject(scr->memDc, s_fontLarge);
        } else if (s_state == DRAW_PHASE_LEVEL3) {
            (void)SelectObject(scr->memDc, s_fontTiny);
        }

        len = (int)strlen(hint->label);
        (void)GetTextExtentPoint32A(scr->memDc, hint->label, len, &sz);

        tx = r.left + (((r.right - r.left) - (int)sz.cx) / 2);
        ty = r.top + (((r.bottom - r.top) - (int)sz.cy) / 2);

        // A one pixel dark rim in all four diagonal directions: the hint text
        // has to stay readable over whatever wallpaper happens to be there.
        {
            int const dx[4] = { -1, 1, -1, 1 };
            int const dy[4] = { -1, -1, 1, 1 };
            int k;

            for (k = 0; k < 4; ++k) {
                (void)TextOutA(scr->memDc, tx + dx[k], ty + dy[k],
                               hint->label, len);
            }

            tr.left = tx - 1;
            tr.top = ty - 1;
            tr.right = tx + (int)sz.cx + 1;
            tr.bottom = ty + (int)sz.cy + 1;
            Draw_alphaFromLuma(scr->bits, scr->w, scr->w, scr->h, &tr,
                               0U, 0U, 0U, (uint8_t)DRAW_TEXT_SHADOW_A);
        }

        (void)TextOutA(scr->memDc, tx, ty, hint->label, len);

        tr.left = tx;
        tr.top = ty;
        tr.right = tx + (int)sz.cx;
        tr.bottom = ty + (int)sz.cy;
        Draw_alphaFromLuma(scr->bits, scr->w, scr->w, scr->h, &tr,
                           (uint8_t)DRAW_TEXT_R, (uint8_t)DRAW_TEXT_G,
                           (uint8_t)DRAW_TEXT_B, 255U);

        if (s_state == DRAW_PHASE_LEVEL1) {
            (void)SelectObject(scr->memDc, s_fontSmall);
        }
    }

    if (oldFont != NULL) {
        (void)SelectObject(scr->memDc, oldFont);
    }

    Draw_present(scr);
}

static void Draw_repaintAll(void) {
    size_t i;

    for (i = 0; i < s_nScreens; ++i) {
        Draw_paintScreen(&s_screens[i]);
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

    ++s_nScreens;
    return TRUE;
}

//============================================================================
static void Draw_addHint(int const x, int const y, int const w, int const h,
                         char const c) {
    DrawHint * hint;

    DBC_ASSERT(200, s_nHints < DRAW_MAX_HINTS);

    hint = &s_hints[s_nHints];
    hint->x = x;
    hint->y = y;
    hint->w = w;
    hint->h = h;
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

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_keys[row][col]);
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

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_corner[row][col]);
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

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_keys[col][row]);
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

    s_fontLarge = CreateFontA(-56, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    DBC_ASSERT(195, s_fontLarge != NULL);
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
