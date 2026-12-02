// 8042 PS/2 controller, keyboard (scancode set 1) and 3-byte mouse. Both devices are IRQ-driven;
// the main loop only ever reads the "currently held" bitmap / pointer state they maintain.
#include <kernel/cpu.h>
#include <kernel/input.h>
#include <kernel/io.h>
#include <stdio.h>
#include <string.h>

#define PS2_DATA 0x60
#define PS2_CMD  0x64

static int wait_write(void) { for (int i = 0; i < 50000; i++) { if (!(inb(PS2_CMD) & 2)) return 1; io_wait(); } return 0; }
static int wait_read(void)  { for (int i = 0; i < 50000; i++) { if (inb(PS2_CMD) & 1) return 1; io_wait(); } return 0; }

static void ctl_cmd(uint8_t c) { wait_write(); outb(PS2_CMD, c); }
static int  dev_write(int aux, uint8_t b) {
    if (aux) ctl_cmd(0xD4);
    if (!wait_write()) return 0;
    outb(PS2_DATA, b);
    return 1;
}
static int dev_read(uint8_t *b) { if (!wait_read()) return 0; *b = inb(PS2_DATA); return 1; }
static int dev_cmd(int aux, uint8_t cmd) {          // send a command byte, expect 0xFA (with retries on 0xFE)
    for (int tries = 0; tries < 3; tries++) {
        if (!dev_write(aux, cmd)) return 0;
        uint8_t r;
        if (!dev_read(&r)) return 0;
        if (r == 0xFA) return 1;
        if (r != 0xFE) return 0;
    }
    return 0;
}
static void flush(void) { for (int i = 0; i < 64 && (inb(PS2_CMD) & 1); i++) { inb(PS2_DATA); io_wait(); } }

// ============================================================================================
// keyboard
// ============================================================================================
static volatile uint32_t held[KEY_MAX / 32];
static volatile uint32_t kbd_events;

// scancode set 1 -> raylib key code (0 = unmapped)
static const uint16_t sc_base[0x59] = {
    [0x01] = 256,
    [0x02] = '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 259, 258,
    [0x10] = 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '[', ']', 257, 341,
    [0x1E] = 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ';', '\'', '`', 340, '\\',
    [0x2C] = 'Z', 'X', 'C', 'V', 'B', 'N', 'M', ',', '.', '/', 344, 332, 342, ' ', 280,
    [0x3B] = 290, 291, 292, 293, 294, 295, 296, 297, 298, 299, 282, 281,
    [0x47] = 327, 328, 329, 333, 324, 325, 326, 334, 321, 322, 323, 320, 330,
    [0x57] = 300, 301,
};

static uint16_t sc_ext(uint8_t c) {                 // after an 0xE0 prefix
    switch (c) {
        case 0x1C: return 335;   // keypad enter
        case 0x1D: return 345;   // right ctrl
        case 0x35: return 331;   // keypad /
        case 0x37: return 283;   // print screen
        case 0x38: return 346;   // right alt (AltGr)
        case 0x47: return 268;   // home
        case 0x48: return 265;   // up
        case 0x49: return 266;   // page up
        case 0x4B: return 263;   // left
        case 0x4D: return 262;   // right
        case 0x4F: return 269;   // end
        case 0x50: return 264;   // down
        case 0x51: return 267;   // page down
        case 0x52: return 260;   // insert
        case 0x53: return 261;   // delete
        case 0x5B: return 343;   // left super
        case 0x5C: return 347;   // right super
        case 0x5D: return 348;   // menu
        default:   return 0;     // includes the fake shifts 0x2A/0x36 that surround print screen
    }
}

static volatile uint32_t hotkey_latch;      // bit n set: hotkey n was pressed while Ctrl+Alt were down

static int kbd_down_raw(int a, int b) {
    return ((held[a >> 5] >> (a & 31)) & 1) || ((held[b >> 5] >> (b & 31)) & 1);
}
static int hotkey_index(int key) {
    switch (key) {
        case KEY_PAGE_UP: return HK_PGUP;  case KEY_PAGE_DOWN: return HK_PGDN;
        case KEY_P: return HK_P;           case KEY_R: return HK_R;
        case KEY_S: return HK_S;           case KEY_DELETE: return HK_DEL;
        case KEY_END: return HK_END;       default: return -1;
    }
}
static void key_event(uint16_t key, int down) {
    if (!key || key >= KEY_MAX) return;
    if (down && kbd_down_raw(KEY_LEFT_CONTROL, KEY_RIGHT_CONTROL) && kbd_down_raw(KEY_LEFT_ALT, KEY_RIGHT_ALT)) {
        int h = hotkey_index(key);
        if (h >= 0) hotkey_latch |= 1u << h;
    }
    if (down) held[key >> 5] |= 1u << (key & 31); else held[key >> 5] &= ~(1u << (key & 31));
    kbd_events++;
}

static void kbd_irq(void) {
    static int ext, skip;
    while ((inb(PS2_CMD) & 0x21) == 0x01) {        // data waiting, and it is not mouse data
        uint8_t sc = inb(PS2_DATA);
        if (skip) { skip--; continue; }
        if (sc == 0xE0) { ext = 1; continue; }
        if (sc == 0xE1) { skip = 5; continue; }    // pause/break: swallow the rest of the sequence
        if (sc == 0xFA || sc == 0xFE || sc == 0xAA) continue;   // ack / resend / self-test
        int down = !(sc & 0x80);
        sc &= 0x7F;
        uint16_t key = ext ? sc_ext(sc) : (sc < 0x59 ? sc_base[sc] : 0);
        ext = 0;
        key_event(key, down);
    }
}

uint32_t kbd_take_hotkeys(void) {
    uint32_t v = hotkey_latch;
    hotkey_latch &= ~v;
    return v;
}

int kbd_down(int key) {
    return key > 0 && key < KEY_MAX && (held[key >> 5] >> (key & 31)) & 1;
}
int kbd_held(int *keys, int max) {
    int n = 0;
    for (int w = 0; w < KEY_MAX / 32 && n < max; w++) {
        uint32_t bits = held[w];
        while (bits && n < max) {
            int b = __builtin_ctz(bits);
            keys[n++] = w * 32 + b;
            bits &= bits - 1;
        }
    }
    return n;
}
uint32_t kbd_event_count(void) { return kbd_events; }

// ============================================================================================
// mouse
// ============================================================================================
static volatile int mx, my, mbtn, mw = 640, mh = 480, mouse_ok;

static void mouse_irq(void) {
    static uint8_t pkt[3]; static int n;
    while ((inb(PS2_CMD) & 0x21) == 0x21) {        // data waiting AND it is aux data
        uint8_t b = inb(PS2_DATA);
        if (n == 0 && !(b & 8)) continue;          // out of sync: byte 0 always has bit 3 set
        pkt[n++] = b;
        if (n < 3) continue;
        n = 0;
        if (pkt[0] & 0xC0) continue;               // overflow: drop
        int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
        int dy = pkt[2] - ((pkt[0] << 3) & 0x100);
        int x = mx + dx, y = my - dy;
        if (x < 0) x = 0;
        if (x > mw - 1) x = mw - 1;
        if (y < 0) y = 0;
        if (y > mh - 1) y = mh - 1;
        mx = x; my = y; mbtn = pkt[0] & 7;
    }
}

void mouse_set_bounds(int w, int h) {
    mw = w; mh = h;
    mx = w / 2; my = h / 2;
}
void mouse_get(int *x, int *y, uint8_t *b) { *x = mx; *y = my; *b = (uint8_t)mbtn; }
int  mouse_present(void) { return mouse_ok; }

// ============================================================================================
// controller bring-up
// ============================================================================================
void init_ps2(void) {
    ctl_cmd(0xAD);                       // disable keyboard port
    ctl_cmd(0xA7);                       // disable mouse port
    flush();

    ctl_cmd(0x20); uint8_t cfg = wait_read() ? inb(PS2_DATA) : 0x45;
    cfg &= (uint8_t)~0x03;               // no IRQs while we talk to the devices
    cfg |= 0x40;                         // translate to scancode set 1
    ctl_cmd(0x60); wait_write(); outb(PS2_DATA, cfg);

    ctl_cmd(0xAA);                       // controller self test (result ignored: some USB-legacy emulations lie)
    if (wait_read()) inb(PS2_DATA);
    ctl_cmd(0x60); wait_write(); outb(PS2_DATA, cfg);    // the self test may reset the config byte

    ctl_cmd(0xAE);                       // keyboard port on
    ctl_cmd(0xA8);                       // mouse port on
    flush();

    // keyboard: enable scanning
    dev_cmd(0, 0xF4);

    // mouse: reset, defaults, enable data reporting. Every step has a timeout: no mouse is not fatal.
    uint8_t r;
    mouse_ok = 0;
    if (dev_write(1, 0xFF) && dev_read(&r) && r == 0xFA && dev_read(&r) && r == 0xAA) {
        dev_read(&r);                    // device id (0x00)
        if (dev_cmd(1, 0xF6) && dev_cmd(1, 0xF4)) mouse_ok = 1;
    }
    flush();

    cfg |= 0x01;                         // keyboard IRQ
    if (mouse_ok) cfg |= 0x02;           // mouse IRQ
    cfg &= (uint8_t)~0x30;               // both clocks running
    ctl_cmd(0x60); wait_write(); outb(PS2_DATA, cfg);

    irq_install(1, kbd_irq);
    if (mouse_ok) irq_install(12, mouse_irq);
    kprintf("ps2: keyboard ok, mouse %s\n", mouse_ok ? "ok" : "not found");
}
