// =============================================================================
// quartz86 - runtime_setup.h
// -----------------------------------------------------------------------------
// Lifecycle + kernel-facing control interface of the display/input runtime (RunCtx). This is the
// bare-metal replacement of the raylib runtime: it owns the VM's pixel layer and text layer, and
// composes both straight into the physical linear framebuffer.
// =============================================================================
#ifndef RUNTIME_SETUP_H
#define RUNTIME_SETUP_H

#include <stdint.h>
#include "runtime.h"
#include <kernel/fb.h>

typedef struct RunCtx RunCtx;  // opaque; defined in runtime.c

typedef enum { SCALE_AUTO = 0, SCALE_FIXED, SCALE_PROGRAM } ScaleMode;

RunCtx *runtime_create(const fb_info_t *fb, int video_mode, ScaleMode smode, float scale, int fps, int cursor);
void    runtime_destroy(RunCtx *rt);
int     runtime_video_mode_dims(int mode, int *screen_w, int *screen_h, int *term_cols, int *term_rows);
void    runtime_get_video(RunCtx *rt, int *video_mode, int *screen_w, int *screen_h, float *scale, int *fps);
void    runtime_set_fps(RunCtx *rt, int fps);
void    runtime_zoom(RunCtx *rt, float delta);                 // manual zoom (Ctrl+Alt+PgUp/PgDn)
void    runtime_tick(RunCtx *rt, uint64_t now_ms);             // cursor blink, OSD expiry
void    runtime_present(RunCtx *rt);                           // compose dirty scanlines into the framebuffer
void    runtime_clear_all(RunCtx *rt);
void    runtime_redraw(RunCtx *rt);                            // force a full repaint

// On-screen message box drawn by the kernel over the picture (bottom-left). line2 may be NULL.
// duration_ms == 0 keeps it until runtime_osd_clear().
void    runtime_osd(RunCtx *rt, const char *line1, const char *line2, uint32_t duration_ms);
void    runtime_osd_clear(RunCtx *rt);

// Paints a message box straight onto the framebuffer, without a RunCtx (used by the panic screen).
void    fb_panic_text(const fb_info_t *fb, const char *const *lines, int nlines);
#endif
