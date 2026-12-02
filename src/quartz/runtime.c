// =============================================================================
// quartz86 - runtime.c
// -----------------------------------------------------------------------------
// Bare-metal replacement of the raylib presentation layer. Same contract as before: the VM calls the
// rt_*() functions declared in runtime.h; nothing in here knows about opcodes.
//
//   pixel layer : RGBA8 bitmap at the video-mode resolution (OP_BUS VIDEO_*), drawn ON TOP
//   text layer  : cols x rows grid of cells rendered with the built-in 8x16 VGA font, drawn UNDERNEATH
//
// Instead of uploading textures to a GPU, runtime_present() composes the two layers scanline by
// scanline directly into the linear framebuffer. Only scanlines touched since the last present are
// recomposed (per-VM-row dirty flags), so an idle or text-only program costs almost nothing.
// Frames are scaled with nearest-neighbour to the physical resolution and centred.
// =============================================================================

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <kernel/cpu.h>
#include <kernel/input.h>

#include "runtime.h"
#include "runtime_setup.h"
#include "font_vga.h"

#define CURSOR_BLINK_MS 500
#define CURSOR_RGB 0x1CFF0Eu             // (28,255,14), same green as the raylib build
#define LIGHTGRAY_RGB 0xC8C8C8u          // raylib LIGHTGRAY (200,200,200)

typedef struct {
    int16_t  glyph;                      // index into font_bitmaps, -1 = empty cell
    uint32_t fg, bg;                     // final 0xRRGGBB (fg already blended over bg, bg over black)
} Cell;

#define ARROW_W 12
#define ARROW_H 19
static const char *const arrow[ARROW_H] = {   // X = black outline, o = white fill
    "X           ", "XX          ", "XoX         ", "XooX        ", "XoooX       ", "XooooX      ",
    "XoooooX     ", "XooooooX    ", "XoooooooX   ", "XooooooooX  ", "XoooooXXXXX ", "XooXooX     ",
    "XoX XooX    ", "XX  XooX    ", "X    XooX   ", "     XooX   ", "      XooX  ", "      XooX  ",
    "       XX   ",
};

struct RunCtx {
    fb_info_t fb;
    // VM side
    uint8_t   video_mode;
    uint16_t  screen_w, screen_h;
    int       cols, rows;
    uint8_t  *gfx;                       // RGBA, screen_w*screen_h*4
    Cell     *cells;
    uint8_t  *vm_dirty;                  // per VM pixel row
    uint32_t *row_sig;                   // signature of each VM row as last presented (skip identical repaints)
    uint32_t  tsig[64];                  // per-present cache of text-row signatures
    uint8_t   tsig_ok[64];
    int       cur_enabled, cur_x, cur_y, cur_blink_on;
    uint64_t  last_blink;
    int       fps;
    int       os_cursor;                 // --cursor: draw the software pointer
    ScaleMode smode;
    float     req_scale;                 // what the user/program asked for (0 = auto)
    // presenter geometry
    float     eff_scale;
    int       dst_w, dst_h, off_x, off_y;
    uint16_t *xmap, *ymap;
    uint32_t *vline, *xline, *pline;
    uint8_t  *phys_dirty;                // per physical row (pointer / OSD changes)
    int       full_dirty, any_dirty;
    int       xrgb;                      // framebuffer is plain 0x00RRGGBB 32bpp: no conversion needed
    // pointer overlay bookkeeping
    int       ptr_x, ptr_y, ptr_drawn;
    // OSD
    char      osd[2][110];
    int       osd_lines, osd_h, osd_x, osd_y, osd_w;
    uint64_t  osd_until, now_ms;
    int       glyph_q;                   // index of '?'
    int       beeping;
};

// ------------------------------------------------------------------------------------------------
// helpers
// ------------------------------------------------------------------------------------------------
static int glyph_index(RunCtx *rt, int cp) {
    int lo = 0, hi = font_glyph_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        int v = font_codepoints[mid];
        if (v == cp) return mid;
        if (v < cp) lo = mid + 1; else hi = mid - 1;
    }
    return rt->glyph_q;                  // raylib also falls back to '?'
}

static inline uint32_t mix8(uint32_t s, uint32_t d, uint32_t a) {
    uint32_t t = s * a + d * (255 - a) + 128;
    return (t + (t >> 8)) >> 8;
}
static inline uint32_t blend_rgb(uint32_t dst, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t a) {
    return (mix8(sr, (dst >> 16) & 255, a) << 16) | (mix8(sg, (dst >> 8) & 255, a) << 8) | mix8(sb, dst & 255, a);
}

int runtime_video_mode_dims(int mode, int *w, int *h, int *cols, int *rows) {
    switch (mode) {
        case 1: *w = 640;  *h = 480; *cols = 80;  *rows = 30; return 1;
        case 2: *w = 1024; *h = 768; *cols = 128; *rows = 48; return 1;
        case 3: *w = 1280; *h = 960; *cols = 160; *rows = 60; return 1;
        default: return 0;
    }
}

static void mark_rows(RunCtx *rt, int y0, int y1) {      // [y0, y1)
    if (y0 < 0) y0 = 0;
    if (y1 > rt->screen_h) y1 = rt->screen_h;
    if (y1 > y0) memset(rt->vm_dirty + y0, 1, (size_t)(y1 - y0));
    rt->any_dirty = 1;
}
static void mark_all(RunCtx *rt) { rt->full_dirty = 1; rt->any_dirty = 1; }

static void cell_reset(Cell *c) { c->glyph = -1; c->fg = LIGHTGRAY_RGB; c->bg = 0; }

static void cell_set(RunCtx *rt, int x, int y, int cp, rt_color fg, rt_color bg) {
    Cell n;
    n.glyph = (cp == 32) ? -1 : (int16_t)glyph_index(rt, cp);   // raylib never draws a space either
    uint32_t bgc = ((bg.r * (uint32_t)bg.a + 127) / 255 << 16) | ((bg.g * (uint32_t)bg.a + 127) / 255 << 8) | ((bg.b * (uint32_t)bg.a + 127) / 255);
    n.bg = bgc;
    n.fg = (fg.a == 255) ? (uint32_t)(fg.r << 16 | fg.g << 8 | fg.b) : blend_rgb(bgc, fg.r, fg.g, fg.b, fg.a);
    Cell *c = &rt->cells[y * rt->cols + x];
    if (c->glyph != n.glyph || c->fg != n.fg || c->bg != n.bg) {
        *c = n;
        mark_rows(rt, y * FONT_H, (y + 1) * FONT_H);
    }
}

// ------------------------------------------------------------------------------------------------
// presenter geometry
// ------------------------------------------------------------------------------------------------
static void compute_geometry(RunCtx *rt) {
    float fit_x = (float)rt->fb.width / rt->screen_w, fit_y = (float)rt->fb.height / rt->screen_h;
    float fit = fit_x < fit_y ? fit_x : fit_y;
    float s;
    if (rt->req_scale <= 0.0f) {                      // auto: biggest whole-number zoom that fits
        s = fit >= 1.0f ? (float)(int)fit : fit;
    } else {
        s = rt->req_scale > fit ? fit : rt->req_scale;
    }
    rt->eff_scale = s;
    rt->dst_w = (int)(rt->screen_w * s); if (rt->dst_w > (int)rt->fb.width)  rt->dst_w = (int)rt->fb.width;
    rt->dst_h = (int)(rt->screen_h * s); if (rt->dst_h > (int)rt->fb.height) rt->dst_h = (int)rt->fb.height;
    if (rt->dst_w < 1) rt->dst_w = 1;
    if (rt->dst_h < 1) rt->dst_h = 1;
    rt->off_x = ((int)rt->fb.width - rt->dst_w) / 2;
    rt->off_y = ((int)rt->fb.height - rt->dst_h) / 2;

    for (int i = 0; i < rt->dst_w; i++) rt->xmap[i] = (uint16_t)((uint32_t)i * rt->screen_w / (uint32_t)rt->dst_w);
    for (int i = 0; i < rt->dst_h; i++) rt->ymap[i] = (uint16_t)((uint32_t)i * rt->screen_h / (uint32_t)rt->dst_h);
    mark_all(rt);
}

static int alloc_video(RunCtx *rt, int mode) {
    int w, h, cols, rows;
    if (!runtime_video_mode_dims(mode, &w, &h, &cols, &rows)) return 0;
    free(rt->gfx); free(rt->cells); free(rt->vm_dirty); free(rt->vline); free(rt->xline); free(rt->row_sig);
    rt->row_sig = calloc((size_t)h, 4);
    rt->gfx = calloc((size_t)w * h, 4);
    rt->cells = malloc((size_t)cols * rows * sizeof(Cell));
    rt->vm_dirty = calloc((size_t)h, 1);
    rt->vline = malloc((size_t)w * 4);
    rt->xline = malloc((size_t)rt->fb.width * 4);
    if (!rt->gfx || !rt->cells || !rt->vm_dirty || !rt->vline || !rt->xline || !rt->row_sig) return 0;
    rt->video_mode = (uint8_t)mode;
    rt->screen_w = (uint16_t)w; rt->screen_h = (uint16_t)h; rt->cols = cols; rt->rows = rows;
    for (int i = 0; i < cols * rows; i++) cell_reset(&rt->cells[i]);
    rt->cur_enabled = 0; rt->cur_x = rt->cur_y = 0;
    compute_geometry(rt);
    return 1;
}

RunCtx *runtime_create(const fb_info_t *fb, int video_mode, ScaleMode smode, float scale, int fps, int cursor) {
    RunCtx *rt = calloc(1, sizeof(*rt));
    if (!rt) return NULL;
    rt->fb = *fb;
    rt->smode = smode;
    rt->req_scale = smode == SCALE_AUTO ? 0.0f : scale;
    rt->fps = fps;
    rt->os_cursor = cursor ? 1 : 0;
    rt->xrgb = fb->bpp == 32 && fb->rpos == 16 && fb->gpos == 8 && fb->bpos == 0 && fb->rsize == 8 && fb->gsize == 8 && fb->bsize == 8;
    rt->glyph_q = 0;
    for (int i = 0; i < font_glyph_count; i++) if (font_codepoints[i] == '?') rt->glyph_q = i;

    rt->xmap = malloc((size_t)fb->width * 2);
    rt->ymap = malloc((size_t)fb->height * 2);
    rt->pline = malloc((size_t)fb->width * 4);
    rt->phys_dirty = calloc(fb->height, 1);
    if (!rt->xmap || !rt->ymap || !rt->pline || !rt->phys_dirty || !alloc_video(rt, video_mode)) {
        printf("Quartz: failed to allocate video buffers\n");
        runtime_destroy(rt);
        return NULL;
    }
    rt->cur_blink_on = 1;
    mouse_set_bounds((int)fb->width, (int)fb->height);
    return rt;
}

void runtime_destroy(RunCtx *rt) {
    if (!rt) return;
    free(rt->gfx); free(rt->cells); free(rt->vm_dirty); free(rt->vline); free(rt->xline); free(rt->row_sig);
    free(rt->xmap); free(rt->ymap); free(rt->pline); free(rt->phys_dirty);
    free(rt);
}

// ------------------------------------------------------------------------------------------------
// host-facing controls
// ------------------------------------------------------------------------------------------------
void runtime_get_video(RunCtx *rt, int *mode, int *w, int *h, float *scale, int *fps) {
    *mode = rt->video_mode; *w = rt->screen_w; *h = rt->screen_h; *scale = rt->eff_scale; *fps = rt->fps;
}
void runtime_set_fps(RunCtx *rt, int fps) { rt->fps = fps; }

void runtime_zoom(RunCtx *rt, float delta) {
    float s = rt->eff_scale + delta;
    if (s < RT_MIN_SCALE) s = RT_MIN_SCALE;
    if (s > RT_MAX_SCALE) s = RT_MAX_SCALE;
    rt->smode = SCALE_FIXED;
    rt->req_scale = s;
    compute_geometry(rt);
}

void runtime_redraw(RunCtx *rt) { mark_all(rt); }

void runtime_clear_all(RunCtx *rt) { rt_screen_reset(rt); }

void runtime_tick(RunCtx *rt, uint64_t now) {
    rt->now_ms = now;
    if (now - rt->last_blink >= CURSOR_BLINK_MS) {
        rt->cur_blink_on = !rt->cur_blink_on;
        rt->last_blink = now;
        if (rt->cur_enabled > 0 && rt->cur_y >= 0 && rt->cur_y < rt->rows)
            mark_rows(rt, rt->cur_y * FONT_H, (rt->cur_y + 1) * FONT_H);
    }
    if (rt->osd_lines && rt->osd_until && now >= rt->osd_until) runtime_osd_clear(rt);
}

// ------------------------------------------------------------------------------------------------
// OSD
// ------------------------------------------------------------------------------------------------
static void mark_phys(RunCtx *rt, int y0, int y1) {
    if (y0 < 0) y0 = 0;
    if (y1 > (int)rt->fb.height) y1 = (int)rt->fb.height;
    if (y1 > y0) memset(rt->phys_dirty + y0, 1, (size_t)(y1 - y0));
    rt->any_dirty = 1;
}

void runtime_osd_clear(RunCtx *rt) {
    if (!rt->osd_lines) return;
    mark_phys(rt, rt->osd_y, rt->osd_y + rt->osd_h);
    rt->osd_lines = 0;
}

void runtime_osd(RunCtx *rt, const char *l1, const char *l2, uint32_t duration_ms) {
    runtime_osd_clear(rt);
    int n = 0, maxlen = 0;
    const char *ls[2] = { l1, l2 };
    for (int i = 0; i < 2; i++) {
        if (!ls[i]) continue;
        strncpy(rt->osd[n], ls[i], sizeof(rt->osd[n]) - 1);
        rt->osd[n][sizeof(rt->osd[n]) - 1] = 0;
        int len = (int)strlen(rt->osd[n]);
        if (len > maxlen) maxlen = len;
        n++;
    }
    if (!n) return;
    rt->osd_lines = n;
    rt->osd_w = (maxlen + 2) * FONT_W;
    if (rt->osd_w > (int)rt->fb.width) rt->osd_w = (int)rt->fb.width;
    rt->osd_h = n * FONT_H + 8;
    rt->osd_x = 0;
    rt->osd_y = (int)rt->fb.height - rt->osd_h;
    rt->osd_until = duration_ms ? rt->now_ms + duration_ms : 0;
    mark_phys(rt, rt->osd_y, rt->osd_y + rt->osd_h);
}

// ------------------------------------------------------------------------------------------------
// composition
// ------------------------------------------------------------------------------------------------
static void compose_vm_row(RunCtx *rt, int y, uint32_t *out) {
    const int cy = y / FONT_H, gy = y % FONT_H;
    const Cell *row = &rt->cells[cy * rt->cols];
    const int cur_here = rt->cur_enabled > 0 && rt->cur_blink_on && rt->cur_y == cy;
    uint32_t *o = out;
    for (int cx = 0; cx < rt->cols; cx++, o += FONT_W) {
        const Cell *c = &row[cx];
        uint32_t fg = c->fg, bg = c->bg;
        unsigned bits = c->glyph >= 0 ? font_bitmaps[c->glyph][gy] : 0;
        if (cur_here && rt->cur_x == cx) {
            if (rt->cur_enabled == 1) { bits = 0xFF; fg = CURSOR_RGB; }
            else {                                          // style 2: 2px bar on the left
                for (int i = 0; i < FONT_W; i++) o[i] = (bits & (0x80u >> i)) ? fg : bg;
                o[0] = CURSOR_RGB; o[1] = CURSOR_RGB;
                continue;
            }
        }
        for (int i = 0; i < FONT_W; i++) o[i] = (bits & (0x80u >> i)) ? fg : bg;
    }
    // pixel layer on top, straight-alpha "source over"
    const uint8_t *g = rt->gfx + (size_t)y * rt->screen_w * 4;
    for (int x = 0; x < rt->screen_w; x++, g += 4) {
        uint32_t a = g[3];
        if (a == 255) out[x] = (uint32_t)(g[0] << 16 | g[1] << 8 | g[2]);
        else if (a) out[x] = blend_rgb(out[x], g[0], g[1], g[2], a);
    }
}

static inline uint32_t pack_px(const fb_info_t *f, uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    return ((r >> (8 - f->rsize)) << f->rpos) | ((g >> (8 - f->gsize)) << f->gpos) | ((b >> (8 - f->bsize)) << f->bpos);
}

static void store_line(RunCtx *rt, int py, const uint32_t *src) {
    uint8_t *dst = rt->fb.addr + (size_t)py * rt->fb.pitch;
    int w = (int)rt->fb.width;
    if (rt->xrgb) { memcpy(dst, src, (size_t)w * 4); return; }
    switch (rt->fb.bpp) {
        case 32: { uint32_t *d = (uint32_t *)dst; for (int x = 0; x < w; x++) d[x] = pack_px(&rt->fb, src[x]); break; }
        case 24: for (int x = 0; x < w; x++) { uint32_t p = pack_px(&rt->fb, src[x]); dst[x*3] = (uint8_t)p; dst[x*3+1] = (uint8_t)(p >> 8); dst[x*3+2] = (uint8_t)(p >> 16); } break;
        case 16: { uint16_t *d = (uint16_t *)dst; for (int x = 0; x < w; x++) d[x] = (uint16_t)pack_px(&rt->fb, src[x]); break; }
    }
}

static void draw_osd_row(RunCtx *rt, int py, uint32_t *line) {
    int ry = py - rt->osd_y;
    int fw = (int)rt->fb.width;
    for (int x = rt->osd_x; x < rt->osd_x + rt->osd_w && x < fw; x++) line[x] = 0x202030;
    if (ry < 4 || ry >= rt->osd_h - 4) return;
    int ly = (ry - 4) / FONT_H, gy = (ry - 4) % FONT_H;
    if (ly >= rt->osd_lines) return;
    const char *s = rt->osd[ly];
    for (int i = 0; s[i]; i++) {
        int gi = glyph_index(rt, (unsigned char)s[i]);
        unsigned bits = font_bitmaps[gi][gy];
        int x0 = rt->osd_x + (i + 1) * FONT_W;
        for (int b = 0; b < FONT_W; b++)
            if ((bits & (0x80u >> b)) && x0 + b < fw) line[x0 + b] = 0xFFFFFF;
    }
}

static void draw_pointer_row(RunCtx *rt, int py, uint32_t *line) {
    int ry = py - rt->ptr_y;
    if (ry < 0 || ry >= ARROW_H) return;
    for (int i = 0; i < ARROW_W; i++) {
        int x = rt->ptr_x + i;
        if (x < 0 || x >= (int)rt->fb.width) continue;
        char c = arrow[ry][i];
        if (c == 'X') line[x] = 0x000000; else if (c == 'o') line[x] = 0xFFFFFF;
    }
}

// Cheap content signatures. Programs often clear and redraw identical content every frame; comparing
// a row's signature with what is already on screen avoids recomposing (and re-uploading) it.
static uint32_t text_row_sig(RunCtx *rt, int cy) {
    if (rt->tsig_ok[cy]) return rt->tsig[cy];
    uint32_t h = 2166136261u;
    const Cell *c = &rt->cells[cy * rt->cols];
    for (int i = 0; i < rt->cols; i++, c++) {
        h = (h ^ (uint32_t)(int32_t)c->glyph) * 16777619u;
        h = (h ^ c->fg) * 16777619u;
        h = (h ^ c->bg) * 16777619u;
    }
    if (rt->cur_enabled > 0 && rt->cur_blink_on && rt->cur_y == cy)
        h = (h ^ (uint32_t)(rt->cur_x * 4 + rt->cur_enabled + 1)) * 16777619u;
    rt->tsig[cy] = h; rt->tsig_ok[cy] = 1;
    return h;
}

static uint32_t row_signature(RunCtx *rt, int vy) {
    const uint32_t *g = (const uint32_t *)(rt->gfx + (size_t)vy * rt->screen_w * 4);
    uint32_t h = 2166136261u;
    for (int x = 0; x < rt->screen_w; x++) h = (h ^ g[x]) * 16777619u;
    return h * 31u + text_row_sig(rt, vy / FONT_H);
}

void runtime_present(RunCtx *rt) {
    // software mouse pointer: remember where it was drawn so both spots get repainted when it moves
    int mx, my; uint8_t mb;
    mouse_get(&mx, &my, &mb);
    if (rt->os_cursor && mouse_present()) {
        if (!rt->ptr_drawn || mx != rt->ptr_x || my != rt->ptr_y) {
            if (rt->ptr_drawn) mark_phys(rt, rt->ptr_y, rt->ptr_y + ARROW_H);
            rt->ptr_x = mx; rt->ptr_y = my; rt->ptr_drawn = 1;
            mark_phys(rt, my, my + ARROW_H);
        }
    } else if (rt->ptr_drawn) {
        mark_phys(rt, rt->ptr_y, rt->ptr_y + ARROW_H);
        rt->ptr_drawn = 0;
    }

    if (!rt->any_dirty) return;

    memset(rt->tsig_ok, 0, sizeof(rt->tsig_ok));
    for (int vy = 0; vy < rt->screen_h; vy++) {
        if (!rt->full_dirty && !rt->vm_dirty[vy]) continue;
        uint32_t sg = row_signature(rt, vy);
        if (!rt->full_dirty && sg == rt->row_sig[vy]) rt->vm_dirty[vy] = 0;   // identical to what is on screen
        rt->row_sig[vy] = sg;
    }

    const int fw = (int)rt->fb.width, fh = (int)rt->fb.height;
    int cached = -1;
    const uint32_t *xl = rt->xline;
    for (int py = 0; py < fh; py++) {
        int inside = py >= rt->off_y && py < rt->off_y + rt->dst_h;
        int vy = inside ? rt->ymap[py - rt->off_y] : -1;
        int need = rt->full_dirty || rt->phys_dirty[py] || (inside && rt->vm_dirty[vy]);
        if (!need) continue;

        uint32_t *line = rt->pline;
        memset(line, 0, (size_t)fw * 4);
        if (inside) {
            if (vy != cached) {
                compose_vm_row(rt, vy, rt->vline);
                if (rt->dst_w == rt->screen_w) memcpy(rt->xline, rt->vline, (size_t)rt->dst_w * 4);
                else for (int x = 0; x < rt->dst_w; x++) rt->xline[x] = rt->vline[rt->xmap[x]];
                cached = vy;
            }
            memcpy(line + rt->off_x, xl, (size_t)rt->dst_w * 4);
        }
        if (rt->ptr_drawn) draw_pointer_row(rt, py, line);
        if (rt->osd_lines && py >= rt->osd_y && py < rt->osd_y + rt->osd_h) draw_osd_row(rt, py, line);
        store_line(rt, py, line);
        rt->phys_dirty[py] = 0;
    }
    memset(rt->vm_dirty, 0, rt->screen_h);
    rt->full_dirty = 0;
    rt->any_dirty = 0;
}

// ------------------------------------------------------------------------------------------------
// rt_*  (called by the VM through bus.c / vm.c)
// ------------------------------------------------------------------------------------------------
int rt_video(void *rtp, uint8_t video_mode, uint16_t fps, float scale, uint8_t cursor) {
    RunCtx *rt = rtp;
    int w, h, c, r;
    if (!runtime_video_mode_dims(video_mode, &w, &h, &c, &r)) return 0;
    if (video_mode != rt->video_mode && !alloc_video(rt, video_mode)) return 0;
    rt->fps = fps < 1 ? 1 : (fps > 1000 ? 1000 : fps);
    if (rt->smode == SCALE_PROGRAM) {
        rt->req_scale = scale < RT_MIN_SCALE ? RT_MIN_SCALE : (scale > RT_MAX_SCALE ? RT_MAX_SCALE : scale);
    }
    rt->os_cursor = cursor ? 1 : 0;
    compute_geometry(rt);
    return 1;
}

void rt_video_info(void *rtp, uint8_t *video_mode, uint16_t *fps, float *scale, uint8_t *cursor) {
    RunCtx *rt = rtp;
    *video_mode = rt->video_mode; *fps = (uint16_t)rt->fps; *scale = rt->eff_scale; *cursor = (uint8_t)rt->os_cursor;
}

void rt_screen_reset(void *rtp) {
    RunCtx *rt = rtp;
    memset(rt->gfx, 0, (size_t)rt->screen_w * rt->screen_h * 4);
    for (int i = 0; i < rt->cols * rt->rows; i++) cell_reset(&rt->cells[i]);
    rt->cur_enabled = 0;
    mark_all(rt);
}

static inline void blend_pixel(uint8_t *dst, const uint8_t *src) {
    uint8_t sa = src[3];
    if (sa == 255) { dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255; return; }
    if (sa == 0) return;
    uint8_t da = dst[3];
    uint32_t inv_sa = 255 - sa;
    uint32_t out_a = sa + (uint32_t)(da * inv_sa) / 255;
    for (int c = 0; c < 3; c++) {
        uint32_t num = (uint32_t)src[c] * sa + (uint32_t)dst[c] * ((uint32_t)(da * inv_sa) / 255);
        dst[c] = (out_a > 0) ? (uint8_t)(num / out_a) : 0;
    }
    dst[3] = (uint8_t)out_a;
}

void rt_frame(void *rtp, const uint8_t *data, uint16_t x, uint16_t y, uint16_t h, uint16_t w) {
    RunCtx *rt = rtp;
    if (x >= rt->screen_w || y >= rt->screen_h) return;
    uint16_t src_stride = w;
    if (x + w > rt->screen_w) w = (uint16_t)(rt->screen_w - x);
    if (y + h > rt->screen_h) h = (uint16_t)(rt->screen_h - y);
    for (uint16_t row = 0; row < h; row++) {
        uint8_t *dst = &rt->gfx[((size_t)(y + row) * rt->screen_w + x) * 4];
        const uint8_t *src = data + (size_t)row * src_stride * 4;
        for (uint16_t col = 0; col < w; col++) blend_pixel(&dst[col * 4], &src[col * 4]);
    }
    mark_rows(rt, y, y + h);
}

void rt_pix(void *rtp, uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    RunCtx *rt = rtp;
    if (x >= rt->screen_w || y >= rt->screen_h) return;
    uint8_t *p = &rt->gfx[((size_t)y * rt->screen_w + x) * 4];
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    rt->vm_dirty[y] = 1; rt->any_dirty = 1;
}

void rt_raw(void *rtp, const uint8_t *data, uint32_t len, uint32_t offset) {
    RunCtx *rt = rtp;
    uint32_t fb_size = (uint32_t)rt->screen_w * rt->screen_h * 4;
    if ((uint64_t)offset + len > fb_size || len == 0) return;
    memcpy(&rt->gfx[offset], data, len);
    mark_rows(rt, (int)(offset / (rt->screen_w * 4u)), (int)((offset + len - 1) / (rt->screen_w * 4u)) + 1);
}

void rt_clear(void *rtp) {
    RunCtx *rt = rtp;
    memset(rt->gfx, 0, (size_t)rt->screen_w * rt->screen_h * 4);
    mark_rows(rt, 0, rt->screen_h);
}

void rt_clear_color(void *rtp, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    RunCtx *rt = rtp;
    if (!r && !g && !b && !a) { rt_clear(rtp); return; }
    uint32_t px = (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;   // bytes R,G,B,A
    uint32_t *d = (uint32_t *)rt->gfx;
    size_t n = (size_t)rt->screen_w * rt->screen_h;
    for (size_t i = 0; i < n; i++) d[i] = px;
    mark_rows(rt, 0, rt->screen_h);
}

void rt_getres(void *rtp, uint16_t *screen_h, uint16_t *screen_w) {
    RunCtx *rt = rtp;
    *screen_h = rt->screen_h; *screen_w = rt->screen_w;
}

// ---- audio: the PC speaker is all a bare machine has ------------------------------------------
void rt_bell(void *rtp) { (void)rtp; pcspk_beep(880, 150); }

void rt_sound(void *rtp, const uint8_t *data, uint32_t len) {
    (void)rtp; (void)data; (void)len;
    // No PCM hardware driver in quartz86: a WAV clip degrades to a short beep so programs still
    // give audible feedback. (BUS_DEV_AUDIO still reports "present" and accepts the transfer.)
    pcspk_beep(660, 120);
}

// ---- text layer ---------------------------------------------------------------------------------
void rt_char(void *rtp, uint16_t x, uint16_t y, uint16_t cp, rt_color fg, rt_color bg) {
    RunCtx *rt = rtp;
    if (x >= rt->cols || y >= rt->rows) return;
    cell_set(rt, x, y, cp, fg, bg);
}

void rt_txtclear(void *rtp) {
    RunCtx *rt = rtp;
    for (int i = 0; i < rt->cols * rt->rows; i++) cell_reset(&rt->cells[i]);
    mark_rows(rt, 0, rt->screen_h);
}

void rt_txtframe(void *rtp, const uint8_t *data, uint16_t x, uint16_t y, uint16_t h, uint16_t w) {
    RunCtx *rt = rtp;
    uint16_t rw = w, rh = h;
    if (x >= rt->cols || y >= rt->rows) return;
    if (x + rw > rt->cols) rw = (uint16_t)(rt->cols - x);
    if (y + rh > rt->rows) rh = (uint16_t)(rt->rows - y);
    for (uint16_t dy = 0; dy < rh; dy++)
        for (uint16_t dx = 0; dx < rw; dx++) {
            const uint8_t *p = data + (uint32_t)(dy * w + dx) * 10;
            uint16_t cp = (uint16_t)(p[0] | (p[1] << 8));
            rt_color fg = { p[2], p[3], p[4], p[5] }, bg = { p[6], p[7], p[8], p[9] };
            cell_set(rt, x + dx, y + dy, cp, fg, bg);
        }
}

void rt_getermres(void *rtp, uint16_t *cols, uint16_t *rows) {
    RunCtx *rt = rtp;
    *cols = (uint16_t)rt->cols; *rows = (uint16_t)rt->rows;
}

static void cursor_dirty(RunCtx *rt) {
    if (rt->cur_y >= 0 && rt->cur_y < rt->rows) mark_rows(rt, rt->cur_y * FONT_H, (rt->cur_y + 1) * FONT_H);
}
void rt_curset(void *rtp, uint16_t x, uint16_t y) {
    RunCtx *rt = rtp;
    if (rt->cur_enabled) cursor_dirty(rt);
    rt->cur_x = x; rt->cur_y = y;
    if (rt->cur_enabled) cursor_dirty(rt);
}
void rt_curget(void *rtp, uint16_t *x, uint16_t *y) {
    RunCtx *rt = rtp;
    *x = (uint16_t)rt->cur_x; *y = (uint16_t)rt->cur_y;
}
void rt_curena(void *rtp, uint8_t enabled) {
    RunCtx *rt = rtp;
    cursor_dirty(rt);
    rt->cur_enabled = enabled;
}

// ---- input --------------------------------------------------------------------------------------
void rt_mouse(void *rtp, uint16_t *x, uint16_t *y, uint8_t *b) {
    RunCtx *rt = rtp;
    int px, py; uint8_t btn;
    mouse_get(&px, &py, &btn);
    int lx = (int)((int64_t)(px - rt->off_x) * rt->screen_w / rt->dst_w);
    int ly = (int)((int64_t)(py - rt->off_y) * rt->screen_h / rt->dst_h);
    if (px < rt->off_x) lx = 0;
    if (py < rt->off_y) ly = 0;
    if (lx < 0) lx = 0;
    if (ly < 0) ly = 0;
    if (lx >= rt->screen_w) lx = rt->screen_w - 1;
    if (ly >= rt->screen_h) ly = rt->screen_h - 1;
    *x = (uint16_t)lx; *y = (uint16_t)ly; *b = btn;
}

void rt_keyboard(void *rtp, int *count, int *keys, int max_keys) {
    (void)rtp;
    *count = kbd_held(keys, max_keys < 4 ? max_keys : 4);
}

void rt_poll(void *rtp, uint16_t *mx, uint16_t *my, uint8_t *mb, int *kcount, uint16_t keys[4]) {
    rt_mouse(rtp, mx, my, mb);
    int k[4] = {0, 0, 0, 0}, n = 0;
    rt_keyboard(rtp, &n, k, 4);
    *kcount = n;
    for (int i = 0; i < 4; i++) keys[i] = (uint16_t)k[i];
}

void rt_txt_mouse(void *rtp, uint16_t *col, uint16_t *row, uint8_t *b) {
    RunCtx *rt = rtp;
    uint16_t px, py;
    rt_mouse(rtp, &px, &py, b);
    uint32_t c = (uint32_t)px * (uint32_t)rt->cols / rt->screen_w;
    uint32_t r = (uint32_t)py * (uint32_t)rt->rows / rt->screen_h;
    if (c >= (uint32_t)rt->cols) c = (uint32_t)rt->cols - 1;
    if (r >= (uint32_t)rt->rows) r = (uint32_t)rt->rows - 1;
    *col = (uint16_t)c; *row = (uint16_t)r;
}

void rt_txt_poll(void *rtp, uint16_t *col, uint16_t *row, uint8_t *mb, int *kcount, uint16_t keys[4]) {
    rt_txt_mouse(rtp, col, row, mb);
    int k[4] = {0, 0, 0, 0}, n = 0;
    rt_keyboard(rtp, &n, k, 4);
    *kcount = n;
    for (int i = 0; i < 4; i++) keys[i] = (uint16_t)k[i];
}

// ------------------------------------------------------------------------------------------------
// panic screen helper (no RunCtx: the machine may be in a very bad state)
// ------------------------------------------------------------------------------------------------
void fb_panic_text(const fb_info_t *fb, const char *const *lines, int nlines) {
    fb_info_t f = *fb;
    for (uint32_t y = 0; y < f.height; y++) {
        uint8_t *row = f.addr + (size_t)y * f.pitch;
        for (uint32_t x = 0; x < f.width; x++) {
            uint32_t rgb = 0x600000;
            uint32_t r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
            uint32_t p = ((r >> (8 - f.rsize)) << f.rpos) | ((g >> (8 - f.gsize)) << f.gpos) | ((b >> (8 - f.bsize)) << f.bpos);
            if (f.bpp == 32) ((uint32_t *)row)[x] = p;
            else if (f.bpp == 16) ((uint16_t *)row)[x] = (uint16_t)p;
            else { row[x*3] = (uint8_t)p; row[x*3+1] = (uint8_t)(p >> 8); row[x*3+2] = (uint8_t)(p >> 16); }
        }
    }
    for (int l = 0; l < nlines; l++) {
        for (int i = 0; lines[l][i]; i++) {
            int gi = -1;
            for (int k = 0; k < font_glyph_count; k++) if (font_codepoints[k] == (unsigned char)lines[l][i]) { gi = k; break; }
            if (gi < 0) continue;
            for (int gy = 0; gy < FONT_H; gy++) {
                unsigned bits = font_bitmaps[gi][gy];
                uint8_t *row = f.addr + (size_t)(16 + l * 20 + gy) * f.pitch;
                for (int b = 0; b < FONT_W; b++) {
                    if (!(bits & (0x80u >> b))) continue;
                    uint32_t x = 16 + (uint32_t)i * FONT_W + (uint32_t)b;
                    if (x >= f.width) continue;
                    if (f.bpp == 32) ((uint32_t *)row)[x] = 0xFFFFFFFFu;
                    else if (f.bpp == 16) ((uint16_t *)row)[x] = 0xFFFF;
                    else { row[x*3] = row[x*3+1] = row[x*3+2] = 0xFF; }
                }
            }
        }
    }
}
