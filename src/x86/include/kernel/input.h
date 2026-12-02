#ifndef KERNEL_INPUT_H
#define KERNEL_INPUT_H
#include <stdint.h>

// Key codes are raylib's KEY_* values, because that is what Quartz programs were written against.
enum {
    KEY_SPACE = 32, KEY_P = 80, KEY_R = 82, KEY_S = 83,
    KEY_ESCAPE = 256, KEY_DELETE = 261, KEY_PAGE_UP = 266, KEY_PAGE_DOWN = 267, KEY_END = 269,
    KEY_LEFT_SHIFT = 340, KEY_LEFT_CONTROL = 341, KEY_LEFT_ALT = 342,
    KEY_RIGHT_SHIFT = 344, KEY_RIGHT_CONTROL = 345, KEY_RIGHT_ALT = 346,
    KEY_MAX = 512
};

enum { HK_PGUP, HK_PGDN, HK_P, HK_R, HK_S, HK_DEL, HK_END };   // host shortcuts: Ctrl+Alt+<key>
uint32_t kbd_take_hotkeys(void);           // bitmask of HK_* pressed since the last call (latched in the IRQ,
                                           // so a quick tap is never missed even if a frame is slow)

void init_ps2(void);                       // 8042 + keyboard (IRQ1) + mouse (IRQ12)

int  kbd_down(int key);                    // is this key held right now?
int  kbd_held(int *keys, int max);         // held keys in ascending order, returns how many were stored
uint32_t kbd_event_count(void);            // bumps on every press/release (cheap "did anything happen" test)

void mouse_set_bounds(int w, int h);       // physical pixels the pointer may roam over
void mouse_get(int *x, int *y, uint8_t *buttons);   // buttons: bit0 left, bit1 right, bit2 middle
int  mouse_present(void);
#endif
