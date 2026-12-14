//============================================================================
#include <windows.h>
#include <stdlib.h>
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
#define DRAW_MAX_HINTS 512U
#define DRAW_QUEUE_LEN 64U

// The glyphs are drawn white and then tinted during the premultiply pass, so
// the coverage comes from the luminance and the colour is decided here.
#define DRAW_TEXT_LUMA_MIN 40U     // glyph pixels are this much brighter
// Priority is expressed by alpha alone: the floor you act on is bright, the
// floor it previews is faint. The outline carries the shape across both light
// and dark desktops, while the palette flips ink and outline polarity.
#define DRAW_TEXT_RIM_L1 2         // big letters take a two-pixel rim
#define DRAW_TEXT_RIM 1

// The proxy indicator is a lower-key corner mark: same glyph shape, a dimmer
// fill and rim so it reads as a status line rather than part of the grid.
#define DRAW_STATUS_TEXT "proxy: on"
#define DRAW_STATUS_MARGIN 16

#define DRAW_GRID_W_L1 2           // level 1: big cells, a visible border
#define DRAW_GRID_W_L2 1           // level 2: small cells, a hairline

// Level 1 is a Mouseless-style two-key grid: the first key picks one of eleven
// columns from the home row, the second picks one of thirty-one rows from the
// whole keyboard. Every cell is labelled with both characters.
static char const s_level1ColKeys[] = "ASDFGHJKL;'";
static char const s_level1RowKeys[] = "QWERTYUIOPASDFGHJKL;'ZXCVBNM,./";

// Level 2 refines the picked cell with the three-row keyboard, ten keys per
// row, so the 3x10 grid fills exactly.
static char const s_level2Keys[] = "QWERTYUIOPASDFGHJKL;ZXCVBNM,./";
#define DRAW_LEVEL2_ROWS 3U

// One fixed palette that works on both background polarities: the glyph fill
// is a single warm gold, but every glyph is outlined twice -- a dark inner rim
// and a light outer rim. Whichever side of the contrast pair matches the
// desktop, the other still separates the fill from it. Grid lines use the same
// light/dark pair, so no desktop sampling or theme switch is needed.
typedef struct {
    uint8_t tileAR;
    uint8_t tileAG;
    uint8_t tileAB;
    uint8_t tileBR;
    uint8_t tileBG;
    uint8_t tileBB;
    uint8_t tileAlphaL1;
    uint8_t tileAlphaL2;
    uint8_t textR;
    uint8_t textG;
    uint8_t textB;
    uint8_t textAlphaL1;
    uint8_t textAlphaL2;
    uint8_t previewTextAlpha;
    uint8_t haloR;
    uint8_t haloG;
    uint8_t haloB;
    uint8_t haloAlpha;
    uint8_t outerHaloR;
    uint8_t outerHaloG;
    uint8_t outerHaloB;
    uint8_t outerHaloAlpha;
    uint8_t previewHaloAlpha;
    uint8_t previewOuterHaloAlpha;
    uint8_t statusAlpha;
    uint8_t statusHaloAlpha;
    uint8_t statusOuterHaloAlpha;
    uint8_t gridLightR;
    uint8_t gridLightG;
    uint8_t gridLightB;
    uint8_t gridLightA;
    uint8_t gridDarkR;
    uint8_t gridDarkG;
    uint8_t gridDarkB;
    uint8_t gridDarkA;
    uint8_t subgridR;
    uint8_t subgridG;
    uint8_t subgridB;
    uint8_t subgridA;
} DrawPalette;

typedef struct {
    int innerRim;
    uint8_t innerAlpha;
    int outerRim; // total radius of the outer pass (inner + outer width)
    uint8_t outerAlpha;
} DrawStroke;

static DrawPalette const s_palette = {
    .tileAR = 110U,
    .tileAG = 135U,
    .tileAB = 165U,
    .tileBR = 165U,
    .tileBG = 135U,
    .tileBB = 110U,
    .tileAlphaL1 = 24U,
    .tileAlphaL2 = 36U,
    .textR = 255U,
    .textG = 210U,
    .textB = 96U,
    .textAlphaL1 = 210U,
    .textAlphaL2 = 230U,
    .previewTextAlpha = 40U,
    .haloR = 8U,
    .haloG = 10U,
    .haloB = 16U,
    .haloAlpha = 230U,
    .outerHaloR = 255U,
    .outerHaloG = 255U,
    .outerHaloB = 255U,
    .outerHaloAlpha = 200U,
    .previewHaloAlpha = 40U,
    .previewOuterHaloAlpha = 40U,
    .statusAlpha = 130U,
    .statusHaloAlpha = 110U,
    .statusOuterHaloAlpha = 85U,
    .gridLightR = 235U,
    .gridLightG = 244U,
    .gridLightB = 255U,
    .gridLightA = 225U,
    .gridDarkR = 6U,
    .gridDarkG = 10U,
    .gridDarkB = 18U,
    .gridDarkA = 210U,
    .subgridR = 140U,
    .subgridG = 150U,
    .subgridB = 170U,
    .subgridA = 45U
};

static DrawPalette const * const s_pal = &s_palette;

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
    DRAW_PHASE_LEVEL2
} DrawPhase;

typedef enum {
    DRAW_SIG_ENTER = 0,
    DRAW_SIG_KEY,
    DRAW_SIG_LEAVE,
    DRAW_SIG_PROXY_ON,
    DRAW_SIG_PROXY_OFF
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
    uint32_t * level1Bits; // pre-rendered level-1 frame, copied on repaint
    int x;
    int y;
    int w;
    int h;
    bool primary;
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
static bool s_proxyOn;
static bool s_visible;
static DrawHint s_hints[DRAW_MAX_HINTS]; // the level the user is acting on
static uint16_t s_nHints;
static char s_pendingFirst;       // first key of a level-1 pair
static bool s_pendingFirstReleased;
static bool s_dirty;

static HFONT s_fontLarge;   // two-character label filling a level-1 cell
static HFONT s_fontSmall;   // proxy status line
static HFONT s_fontTiny;    // one letter filling a level-2 cell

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

static void Draw_updateVisible(void) {
    Draw_setVisible(s_proxyOn || (s_state != DRAW_PHASE_HIDDEN));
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

// Blends the coverage already rendered into the scratch surface within the
// expanded glyph box: the interior becomes the fill, the margin becomes the
// rim. The scratch is cleared for the whole box before drawing, so the rim
// never reads an older label.
static void Draw_blitCoverage(DrawScreen const * const scr,
                              int const xLeft, int const xRight,
                              int const xTop, int const xBottom,
                              uint8_t const cr, uint8_t const cg,
                              uint8_t const cb, uint8_t const scale,
                              uint8_t const hr, uint8_t const hg,
                              uint8_t const hb, uint8_t const rimAlpha,
                              int const rim) {
    static int const ox[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
    static int const oy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
    int x;
    int y;
    int k;
    int r;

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
                    Draw_blendPixel(&dst[x], (uint32_t)hr, (uint32_t)hg,
                                    (uint32_t)hb,
                                    (outline * (uint32_t)rimAlpha) / 255U);
                }
            }
        }
    }
}

// A run of text at an absolute position, using the same scratch coverage and
// rim as a cell glyph. The caller owns the positioning.
static void Draw_textAt(DrawScreen const * const scr, HFONT const font,
                        char const * const text, int const len,
                        int const x, int const y,
                        uint8_t const cr, uint8_t const cg, uint8_t const cb,
                        uint8_t const hr, uint8_t const hg, uint8_t const hb,
                        uint8_t const scale, uint8_t const rimAlpha,
                        int const rim) {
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
    int row;

    (void)GetTextExtentPoint32A(scr->scratchDc, text, len, &sz);

    left = Draw_clamp(x, 0, scr->w);
    right = Draw_clamp(x + (int)sz.cx, 0, scr->w);
    top = Draw_clamp(y, 0, scr->h);
    bottom = Draw_clamp(y + (int)sz.cy, 0, scr->h);

    xLeft = Draw_clamp(left - rim, 0, scr->w);
    xRight = Draw_clamp(right + rim, 0, scr->w);
    xTop = Draw_clamp(top - rim, 0, scr->h);
    xBottom = Draw_clamp(bottom + rim, 0, scr->h);

    if ((right > left) && (bottom > top)) {
        for (row = xTop; row < xBottom; ++row) {
            (void)memset(scr->scratchBits + ((size_t)row * (size_t)scr->w)
                         + xLeft, 0, (size_t)(xRight - xLeft) * sizeof(uint32_t));
        }

        (void)TextOutA(scr->scratchDc, x, y, text, len);

        Draw_blitCoverage(scr, xLeft, xRight, xTop, xBottom, cr, cg, cb,
                          scale, hr, hg, hb, rimAlpha, rim);
    }

    (void)SelectObject(scr->scratchDc, oldFont);
}

// One text pass: outer pass uses scale 0 to draw only the halo; inner pass
// draws the fill plus its rim on top.
static void Draw_textPassAt(DrawScreen const * const scr, HFONT const font,
                            char const * const text, int const len,
                            int const x, int const y,
                            uint8_t const cr, uint8_t const cg,
                            uint8_t const cb, uint8_t const hr,
                            uint8_t const hg, uint8_t const hb,
                            uint8_t const scale, uint8_t const rimAlpha,
                            int const rim) {
    Draw_textAt(scr, font, text, len, x, y, cr, cg, cb, hr, hg, hb, scale,
                rimAlpha, rim);
}

static void Draw_textOver(DrawScreen const * const scr, HFONT const font,
                          char const * const text, int const len,
                          int const x, int const y,
                          uint8_t const cr, uint8_t const cg, uint8_t const cb,
                          uint8_t const fillAlpha,
                          DrawStroke const * const stroke) {
    Draw_textPassAt(scr, font, text, len, x, y, cr, cg, cb,
                    s_pal->outerHaloR, s_pal->outerHaloG, s_pal->outerHaloB,
                    0U, stroke->outerAlpha, stroke->outerRim);
    Draw_textPassAt(scr, font, text, len, x, y, cr, cg, cb,
                    s_pal->haloR, s_pal->haloG, s_pal->haloB, fillAlpha,
                    stroke->innerAlpha, stroke->innerRim);
}

// A two-character level-1 label, centred with a little air between the
// letters so the column and row keys do not read as one glyph.
static void Draw_pairOver(DrawScreen const * const scr, HFONT const font,
                          RECT const * const cell, char const c0,
                          char const c1, uint8_t const cr, uint8_t const cg,
                          uint8_t const cb, uint8_t const fillAlpha,
                          DrawStroke const * const stroke) {
    HGDIOBJ const oldFont = SelectObject(scr->scratchDc, font);
    SIZE sz0;
    SIZE sz1;
    int gap;
    int totalW;
    int height;
    int x;
    int y;
    int pass;

    (void)GetTextExtentPoint32A(scr->scratchDc, &c0, 1, &sz0);
    (void)GetTextExtentPoint32A(scr->scratchDc, &c1, 1, &sz1);

    // Equal gaps before, between and after the two letters: the cell is wide,
    // so let the spacing follow its width instead of the glyph height.
    gap = ((cell->right - cell->left) - (int)sz0.cx - (int)sz1.cx) / 3;
    if (gap < 2) {
        gap = 2;
    }
    totalW = (int)sz0.cx + gap + (int)sz1.cx;
    height = ((int)sz0.cy > (int)sz1.cy) ? (int)sz0.cy : (int)sz1.cy;
    x = cell->left + (((cell->right - cell->left) - totalW) / 2);
    y = cell->top + (((cell->bottom - cell->top) - height) / 2);

    for (pass = 0; pass < 2; ++pass) {
        int const rim = (pass == 0) ? stroke->outerRim : stroke->innerRim;
        uint8_t const hr = (pass == 0) ? s_pal->outerHaloR : s_pal->haloR;
        uint8_t const hg = (pass == 0) ? s_pal->outerHaloG : s_pal->haloG;
        uint8_t const hb = (pass == 0) ? s_pal->outerHaloB : s_pal->haloB;
        uint8_t const alpha = (pass == 0) ? 0U : fillAlpha;
        uint8_t const rimAlpha = (pass == 0) ? stroke->outerAlpha
                                             : stroke->innerAlpha;
        int const left = Draw_clamp(x, 0, scr->w);
        int const right = Draw_clamp(x + totalW, 0, scr->w);
        int const top = Draw_clamp(y, 0, scr->h);
        int const bottom = Draw_clamp(y + height, 0, scr->h);
        int const xLeft = Draw_clamp(left - rim, 0, scr->w);
        int const xRight = Draw_clamp(right + rim, 0, scr->w);
        int const xTop = Draw_clamp(top - rim, 0, scr->h);
        int const xBottom = Draw_clamp(bottom + rim, 0, scr->h);
        int row;

        if ((right <= left) || (bottom <= top)) {
            continue;
        }
        for (row = xTop; row < xBottom; ++row) {
            (void)memset(scr->scratchBits + ((size_t)row * (size_t)scr->w)
                         + xLeft, 0, (size_t)(xRight - xLeft) * sizeof(uint32_t));
        }

        (void)TextOutA(scr->scratchDc, x, y, &c0, 1);
        (void)TextOutA(scr->scratchDc, x + (int)sz0.cx + gap, y, &c1, 1);

        Draw_blitCoverage(scr, xLeft, xRight, xTop, xBottom, cr, cg, cb,
                          alpha, hr, hg, hb, rimAlpha, rim);
    }

    (void)SelectObject(scr->scratchDc, oldFont);
}

static void Draw_labelOver(DrawScreen const * const scr, HFONT const font,
                           RECT const * const cell, char const * const text,
                           uint8_t const cr, uint8_t const cg, uint8_t const cb,
                           uint8_t const fillAlpha,
                           DrawStroke const * const stroke) {
    int const len = (int)strlen(text);

    if (len == 2) {
        Draw_pairOver(scr, font, cell, text[0], text[1], cr, cg, cb,
                      fillAlpha, stroke);
        return;
    }

    {
        HGDIOBJ const oldFont = SelectObject(scr->scratchDc, font);
        SIZE sz;
        int x;
        int y;

        (void)GetTextExtentPoint32A(scr->scratchDc, text, len, &sz);
        (void)SelectObject(scr->scratchDc, oldFont);

        x = cell->left + (((cell->right - cell->left) - (int)sz.cx) / 2);
        y = cell->top + (((cell->bottom - cell->top) - (int)sz.cy) / 2);

        Draw_textOver(scr, font, text, len, x, y, cr, cg, cb, fillAlpha,
                      stroke);
    }
}

// The proxy indicator sits in the primary screen's bottom-left corner. It uses
// the same translucent glyph treatment as the grid, at a lower alpha.
static void Draw_statusOver(DrawScreen const * const scr) {
    static char const text[] = DRAW_STATUS_TEXT;
    HGDIOBJ const oldFont = SelectObject(scr->scratchDc, s_fontSmall);
    int const len = (int)(sizeof(text) - 1U);
    SIZE sz;
    int y;
    DrawStroke const stroke = {
        DRAW_TEXT_RIM,
        s_pal->statusHaloAlpha,
        DRAW_TEXT_RIM + 1,
        s_pal->statusOuterHaloAlpha
    };

    (void)GetTextExtentPoint32A(scr->scratchDc, text, len, &sz);
    (void)SelectObject(scr->scratchDc, oldFont);

    y = scr->h - DRAW_STATUS_MARGIN - (int)sz.cy;
    Draw_textOver(scr, s_fontSmall, text, len, DRAW_STATUS_MARGIN, y,
                  s_pal->textR, s_pal->textG, s_pal->textB,
                  s_pal->statusAlpha, &stroke);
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

// A level-1 cell previews the second floor: the same 13x2 divisions the build
// uses, plus the letters those cells will carry.
static void Draw_previewLevel2(DrawScreen const * const scr,
                               RECT const * const cell, uint32_t const px) {
    int const w = cell->right - cell->left;
    int const h = cell->bottom - cell->top;
    uint8_t const nKeys = (uint8_t)(sizeof(s_level2Keys) - 1U);
    uint8_t const nRows = (uint8_t)DRAW_LEVEL2_ROWS;
    uint8_t const nCols = (uint8_t)((nKeys + nRows - 1U) / nRows);
    DrawStroke const stroke = {
        DRAW_TEXT_RIM,
        s_pal->previewHaloAlpha,
        DRAW_TEXT_RIM + 1,
        s_pal->previewOuterHaloAlpha
    };
    uint8_t row;
    uint8_t col;

    Draw_strokeLattice(scr, cell, nCols, nRows, px);

    for (row = 0U; row < nRows; ++row) {
        for (col = 0U; col < nCols; ++col) {
            uint16_t const idx = (uint16_t)((uint16_t)row * nCols + col);
            RECT r;
            char label[2];

            if (idx >= nKeys) {
                continue;
            }
            r.left = cell->left + (((int)col * w) / (int)nCols);
            r.right = cell->left + ((((int)col + 1) * w) / (int)nCols);
            r.top = cell->top + (((int)row * h) / (int)nRows);
            r.bottom = cell->top + ((((int)row + 1) * h) / (int)nRows);
            label[0] = s_level2Keys[idx];
            label[1] = '\0';

            Draw_labelOver(scr, s_fontTiny, &r, label, s_pal->textR,
                           s_pal->textG, s_pal->textB,
                           s_pal->previewTextAlpha, &stroke);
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

static void Draw_paintContent(DrawScreen const * const scr) {
    uint8_t alpha;
    uint8_t textAlpha;
    DrawStroke stroke;
    HFONT font;
    uint32_t pxA;
    uint32_t pxB;
    uint32_t const gridLightPx = Draw_pixel(s_pal->gridLightR,
                                            s_pal->gridLightG,
                                            s_pal->gridLightB,
                                            s_pal->gridLightA);
    uint32_t const gridDarkPx = Draw_pixel(s_pal->gridDarkR, s_pal->gridDarkG,
                                           s_pal->gridDarkB, s_pal->gridDarkA);
    uint32_t const subPx = Draw_pixel(s_pal->subgridR, s_pal->subgridG,
                                      s_pal->subgridB, s_pal->subgridA);
    size_t i;

    (void)memset(scr->bits, 0,
                 (size_t)scr->w * (size_t)scr->h * sizeof(uint32_t));

    // Every floor is skinned and lettered at its own alpha; nothing is opaque,
    // the screen underneath always reads through.
    switch (s_state) {
        case DRAW_PHASE_LEVEL1: {
            alpha = s_pal->tileAlphaL1;
            textAlpha = s_pal->textAlphaL1;
            stroke.innerRim = DRAW_TEXT_RIM_L1;
            stroke.innerAlpha = s_pal->haloAlpha;
            stroke.outerRim = DRAW_TEXT_RIM_L1 + 1;
            stroke.outerAlpha = s_pal->outerHaloAlpha;
            font = s_fontLarge;
            break;
        }
        case DRAW_PHASE_LEVEL2: {
            alpha = s_pal->tileAlphaL2;
            textAlpha = s_pal->textAlphaL2;
            stroke.innerRim = DRAW_TEXT_RIM;
            stroke.innerAlpha = s_pal->haloAlpha;
            stroke.outerRim = DRAW_TEXT_RIM + 1;
            stroke.outerAlpha = s_pal->outerHaloAlpha;
            font = s_fontTiny;
            break;
        }
        default: {
            alpha = s_pal->tileAlphaL1;
            textAlpha = s_pal->textAlphaL1;
            stroke.innerRim = DRAW_TEXT_RIM;
            stroke.innerAlpha = s_pal->haloAlpha;
            stroke.outerRim = DRAW_TEXT_RIM + 1;
            stroke.outerAlpha = s_pal->outerHaloAlpha;
            font = s_fontSmall;
            break;
        }
    }

    pxA = Draw_pixel(s_pal->tileAR, s_pal->tileAG, s_pal->tileAB, alpha);
    pxB = Draw_pixel(s_pal->tileBR, s_pal->tileBG, s_pal->tileBB, alpha);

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
            // The second floor goes underneath: the level-1 label covers only
            // its own strokes, so the lattice and the small letters stay
            // readable around it, at a lower alpha.
            Draw_previewLevel2(scr, &r, subPx);
        }

        Draw_strokeRect(scr->bits, scr->w, scr->w, scr->h, &r,
                        (s_state == DRAW_PHASE_LEVEL1) ? DRAW_GRID_W_L1
                                                       : DRAW_GRID_W_L2,
                        gridPx);

        Draw_labelOver(scr, font, &r, hint->label, s_pal->textR,
                       s_pal->textG, s_pal->textB, textAlpha, &stroke);
    }
}

static void Draw_paintScreen(DrawScreen const * const scr) {
    if ((s_state == DRAW_PHASE_LEVEL1) && (scr->level1Bits != NULL)) {
        // The level-1 frame is static for a given screen: it was rendered once
        // at startup, so showing it again is only a copy.
        (void)memcpy(scr->bits, scr->level1Bits,
                     (size_t)scr->w * (size_t)scr->h * sizeof(uint32_t));
    } else {
        Draw_paintContent(scr);
    }

    if (s_proxyOn && scr->primary) {
        Draw_statusOver(scr);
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
    scr->primary = false;
    {
        MONITORINFO mi;

        (void)memset(&mi, 0, sizeof mi);
        mi.cbSize = (DWORD)sizeof mi;
        if (GetMonitorInfoW(mon, &mi) != 0) {
            scr->primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0U;
        }
    }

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

    scr->level1Bits = (uint32_t *)malloc((size_t)scr->w * (size_t)scr->h
                                         * sizeof(uint32_t));
    DBC_ASSERT(141, scr->level1Bits != NULL);

    ++s_nScreens;
    return TRUE;
}

//============================================================================
static void Draw_addHint(int const x, int const y, int const w, int const h,
                         char const c0, char const c1, uint8_t const parity) {
    DrawHint * hint;

    DBC_ASSERT(200, s_nHints < DRAW_MAX_HINTS);

    hint = &s_hints[s_nHints];
    hint->x = x;
    hint->y = y;
    hint->w = w;
    hint->h = h;
    hint->parity = parity;
    hint->label[0] = c0;
    hint->label[1] = c1;
    hint->label[2] = '\0';

    ++s_nHints;
}

// Fullscreen Mouseless-style grid: columns are the first keys, rows are the
// second keys, and every cell carries its two-character code.
static void Draw_buildLevel1(void) {
    int const vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int const vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int const vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int const vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    uint8_t const nCols = (uint8_t)(sizeof(s_level1ColKeys) - 1U);
    uint8_t const nRows = (uint8_t)(sizeof(s_level1RowKeys) - 1U);
    uint8_t row;
    uint8_t col;

    s_nHints = 0U;

    for (row = 0U; row < nRows; ++row) {
        int const y0 = vy + (((int)row * vh) / (int)nRows);
        int const y1 = vy + ((((int)row + 1) * vh) / (int)nRows);

        for (col = 0U; col < nCols; ++col) {
            int const x0 = vx + (((int)col * vw) / (int)nCols);
            int const x1 = vx + ((((int)col + 1) * vw) / (int)nCols);

            Draw_addHint(x0, y0, x1 - x0, y1 - y0,
                         s_level1ColKeys[col], s_level1RowKeys[row],
                         (uint8_t)((row + col) & 1U));
        }
    }
}

// One-character grid of the 26 letters inside the cell picked on level 1.
static void Draw_buildLevel2(int const x, int const y,
                            int const w, int const h) {
    uint8_t const nKeys = (uint8_t)(sizeof(s_level2Keys) - 1U);
    uint8_t const nRows = (uint8_t)DRAW_LEVEL2_ROWS;
    uint8_t const nCols = (uint8_t)((nKeys + nRows - 1U) / nRows);
    uint8_t row;
    uint8_t col;

    s_nHints = 0U;

    for (row = 0U; row < nRows; ++row) {
        int const y0 = y + (((int)row * h) / (int)nRows);
        int const y1 = y + ((((int)row + 1) * h) / (int)nRows);

        for (col = 0U; col < nCols; ++col) {
            uint16_t const idx = (uint16_t)((uint16_t)row * nCols + col);
            int x0;
            int x1;

            if (idx >= nKeys) {
                continue;
            }
            x0 = x + (((int)col * w) / (int)nCols);
            x1 = x + ((((int)col + 1) * w) / (int)nCols);

            Draw_addHint(x0, y0, x1 - x0, y1 - y0, s_level2Keys[idx], '\0',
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
    s_pendingFirst = '\0';
    s_pendingFirstReleased = false;
    s_state = DRAW_PHASE_LEVEL1;
    s_dirty = true;
    Draw_updateVisible();
}

static void Draw_doLeave(void) {
    s_state = DRAW_PHASE_HIDDEN;
    s_nHints = 0U;
    s_pendingFirst = '\0';
    s_pendingFirstReleased = false;
    s_dirty = true;
    Draw_updateVisible();
}

static void Draw_doProxyOn(void) {
    s_proxyOn = true;
    s_dirty = true;
    Draw_updateVisible();
}

static void Draw_doProxyOff(void) {
    s_proxyOn = false;
    s_dirty = true;
    Draw_updateVisible();
}

static char Draw_charOf(uint8_t const keyCode) {
    char c;

    if ((keyCode >= (uint8_t)BSP_KEY_A) && (keyCode <= (uint8_t)BSP_KEY_Z)) {
        c = (char)('A' + (keyCode - (uint8_t)BSP_KEY_A));
    } else {
        switch (keyCode) {
            case BSP_KEY_SEMICOLON: {
                c = ';';
                break;
            }
            case BSP_KEY_QUOTE: {
                c = '\'';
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

    if ((c == '\0') || (s_state == DRAW_PHASE_HIDDEN)) {
        return;
    }

    // A release only arms the next press; level 1 waits for the first key's
    // release so its auto-repeat cannot be mistaken for the second key.
    if (pressed == 0U) {
        if ((s_state == DRAW_PHASE_LEVEL1) && (s_pendingFirst == c)) {
            s_pendingFirstReleased = true;
        }
        return;
    }

    if (s_state == DRAW_PHASE_LEVEL1) {
        if (s_pendingFirst == '\0') {
            for (i = 0U; i < s_nHints; ++i) {
                if (s_hints[i].label[0] == c) {
                    s_pendingFirst = c;
                    s_pendingFirstReleased = false;
                    return;
                }
            }
            return;
        }
        if ((c == s_pendingFirst) && !s_pendingFirstReleased) {
            return; // repeat of the first key before it was released
        }
        {
            char const first = s_pendingFirst;

            s_pendingFirst = '\0';
            s_pendingFirstReleased = false;
            for (i = 0U; i < s_nHints; ++i) {
                if ((s_hints[i].label[0] == first) &&
                    (s_hints[i].label[1] == c)) {
                    DrawHint const cell = s_hints[i];

                    // Refine inside the picked cell; the rebuild overwrites
                    // s_hints, so the cell is copied out first.
                    Draw_buildLevel2(cell.x, cell.y, cell.w, cell.h);
                    s_state = DRAW_PHASE_LEVEL2;
                    s_dirty = true;
                    return;
                }
            }
            // Not a valid pair: let this key start a new first key instead.
            for (i = 0U; i < s_nHints; ++i) {
                if (s_hints[i].label[0] == c) {
                    s_pendingFirst = c;
                    s_pendingFirstReleased = false;
                    return;
                }
            }
        }
        return;
    }

    if (s_state == DRAW_PHASE_LEVEL2) {
        for (i = 0U; i < s_nHints; ++i) {
            if (s_hints[i].label[0] == c) {
                BSP_mouseMoveTo(s_hints[i].x + (s_hints[i].w / 2),
                                s_hints[i].y + (s_hints[i].h / 2));
                Draw_doLeave();
                Draw_reportDone();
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
        case DRAW_SIG_PROXY_ON: {
            Draw_doProxyOn();
            break;
        }
        case DRAW_SIG_PROXY_OFF: {
            Draw_doProxyOff();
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

// Renders the static level-1 frame once per screen. The topology and glyphs
// never change while hint mode is in level 1, so repainting is only a copy.
static void Draw_buildLevel1Cache(void) {
    DrawPhase const savedState = s_state;
    uint16_t const savedNHints = s_nHints;
    size_t i;

    s_state = DRAW_PHASE_LEVEL1;
    Draw_buildLevel1();
    for (i = 0U; i < s_nScreens; ++i) {
        DrawScreen * const scr = &s_screens[i];

        Draw_paintContent(scr);
        (void)memcpy(scr->level1Bits, scr->bits,
                     (size_t)scr->w * (size_t)scr->h * sizeof(uint32_t));
    }
    s_state = savedState;
    s_nHints = savedNHints;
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
    s_nHints = 0U;
    Draw_buildLevel1Cache();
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
            if (s_dirty) {
                s_dirty = false;
                if (s_visible) {
                    Draw_repaintAll();
                    Draw_raiseAll();
                }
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
    s_pendingFirst = '\0';
    s_pendingFirstReleased = false;
    s_state = DRAW_PHASE_HIDDEN;
    s_proxyOn = false;
    s_dirty = false;
    s_stop = 0L;

    InitializeCriticalSection(&s_lock);

    {
        // The level-1 label carries two characters: take the height the cell
        // allows, then clamp by the width, because a wide screen is not the
        // only shape a monitor comes in.
        int const nCols = (int)(sizeof(s_level1ColKeys) - 1U);
        int const nRows = (int)(sizeof(s_level1RowKeys) - 1U);
        int const cellW = GetSystemMetrics(SM_CXVIRTUALSCREEN) / nCols;
        int const cellH = GetSystemMetrics(SM_CYVIRTUALSCREEN) / nRows;
        int em = (cellH * 6) / 10;
        int const widthLimit = (cellW * 10) / 12;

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
    {
        int const nCols1 = (int)(sizeof(s_level1ColKeys) - 1U);
        int const nRows1 = (int)(sizeof(s_level1RowKeys) - 1U);
        int const nKeys2 = (int)(sizeof(s_level2Keys) - 1U);
        int const nCols2 = (nKeys2 + (int)DRAW_LEVEL2_ROWS - 1)
                           / (int)DRAW_LEVEL2_ROWS;
        int const cellW = GetSystemMetrics(SM_CXVIRTUALSCREEN) / nCols1 / nCols2;
        int const cellH = GetSystemMetrics(SM_CYVIRTUALSCREEN) / nRows1
                          / (int)DRAW_LEVEL2_ROWS;
        int em = (cellH * 8) / 10;
        int const widthLimit = (cellW * 10) / 6;

        if (em > widthLimit) {
            em = widthLimit;
        }
        DBC_ASSERT(199, em > 0);

        s_fontTiny = CreateFontA(-em, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_TT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                 DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
        DBC_ASSERT(197, s_fontTiny != NULL);
    }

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
    for (size_t i = 0U; i < s_nScreens; ++i) {
        free(s_screens[i].level1Bits);
        s_screens[i].level1Bits = NULL;
    }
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

bool Draw_proxyOn(void) {
    Draw_post(DRAW_SIG_PROXY_ON, 0U, 0U);
    return true;
}

bool Draw_proxyOff(void) {
    Draw_post(DRAW_SIG_PROXY_OFF, 0U, 0U);
    return true;
}
