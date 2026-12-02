// =============================================================================
// quartz86 - kernel.c
// -----------------------------------------------------------------------------
// Bare-metal counterpart of quartz.c: there is no OS, no window and no raylib. GRUB hands over a
// linear framebuffer, we bring up the handful of devices the Quartz machine needs (timer, PS/2
// keyboard+mouse, ATA disks, RTC, PC speaker), build the runtime and the VM, and then run the same
// outer loop quartz.c ran:
//
//     every frame:  handle host shortcuts
//                   run up to INSTRUCTIONS_PER_FRAME VM instructions (stop early on vsync)
//                   compose + present the picture
//                   sleep until the next frame is due (hlt)
//
// Options come from the Multiboot command line (the `multiboot` line in grub.cfg) and use the same
// names as the old command line:  --ram --videomode --fps --scale --cursor --disk0 --disk1 --dump
// =============================================================================

#include <kernel/ata.h>
#include <kernel/boot.h>
#include <kernel/cpu.h>
#include <kernel/fb.h>
#include <kernel/input.h>
#include <kernel/io.h>
#include <kernel/multiboot.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../quartz/vm.h"
#include "../quartz/runtime_setup.h"

#define INSTRUCTIONS_PER_FRAME 200000   // safety valve against VM loops that never vsync
#define PRESENT_INTERVAL_US    16000    // never repaint more often than ~60 Hz, whatever --fps says
#define VERSION "0.1.5-q86"

static fb_info_t g_fb;
static VM vm;

// Called by the exception handler: show something on screen even if we are about to die.
void panic_screen(const char *title, const char *detail) {
    if (!g_fb.addr) return;
    char l1[96], l2[160];
    snprintf(l1, sizeof(l1), "QUARTZ86 KERNEL PANIC: %s", title);
    snprintf(l2, sizeof(l2), "%s", detail);
    const char *lines[] = { l1, l2, "", "See the serial port for the full register dump.", "Reset the machine to continue." };
    fb_panic_text(&g_fb, lines, 5);
}

static void vga_text_fatal(const char *msg) {      // last resort: legacy text mode at 0xB8000
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;
    for (int i = 0; i < 80 * 25; i++) vga[i] = 0x4F20;
    for (int i = 0; msg[i] && i < 80 * 25; i++) vga[i] = (uint16_t)(0x4F00 | (uint8_t)msg[i]);
}

// ---- command line -----------------------------------------------------------------------------
typedef struct {
    int       ram;
    int       video_mode;
    ScaleMode smode;
    float     scale;
    int       fps;
    int       cursor;
    int       dump_serial;
    const char *disk[2];            // NULL = auto, "none" = leave empty
} options_t;

static float parse_float(const char *s) {
    float v = 0, frac = 0.1f;
    while (*s >= '0' && *s <= '9') v = v * 10 + (float)(*s++ - '0');
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { v += (float)(*s - '0') * frac; frac /= 10; }
    return v;
}

static void parse_options(options_t *o, char *cmdline) {
    o->ram = 1024 * 1024;           // quartz.c default
    o->video_mode = 1;
    o->smode = SCALE_AUTO; o->scale = 0;
    o->fps = 120;
    o->cursor = 1;
    o->dump_serial = 0;
    o->disk[0] = o->disk[1] = NULL;

    char *tok[32]; int n = 0;
    for (char *p = cmdline; *p && n < 32; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        tok[n++] = p;
        while (*p && *p != ' ') p++;
    }
    for (int i = (n > 0 && strncmp(tok[0], "--", 2) != 0) ? 1 : 0; i < n; i++) {   // tok[0] is the kernel path (if GRUB passes it)
        const char *k = tok[i], *v = i + 1 < n ? tok[i + 1] : NULL;
        if (!strcmp(k, "--ram") && v) { o->ram = (int)strtoul(v, NULL, 0); i++; }
        else if (!strcmp(k, "--videomode") && v) { o->video_mode = atoi(v); i++; }
        else if (!strcmp(k, "--fps") && v) { o->fps = atoi(v); i++; }
        else if (!strcmp(k, "--cursor") && v) { o->cursor = atoi(v) != 0; i++; }
        else if (!strcmp(k, "--scale") && v) {
            if (!strcmp(v, "auto")) o->smode = SCALE_AUTO;
            else if (!strcmp(v, "program")) { o->smode = SCALE_PROGRAM; o->scale = 1.0f; }
            else { o->smode = SCALE_FIXED; o->scale = parse_float(v); }
            i++;
        }
        else if (!strcmp(k, "--disk0") && v) { o->disk[0] = !strcmp(v, "auto") ? NULL : v; i++; }
        else if (!strcmp(k, "--disk1") && v) { o->disk[1] = !strcmp(v, "auto") ? NULL : v; i++; }
        else if (!strcmp(k, "--dump") && v) { o->dump_serial = !strcmp(v, "serial"); i++; }
        else if (!strcmp(k, "--net") && v) { printf("Quartz: --net is not supported on bare metal (ignored)\n"); i++; }
        else printf("Quartz: unknown or incomplete option: %s\n", k);
    }
    int dummy_w, dummy_h, dc, dr;
    if (!runtime_video_mode_dims(o->video_mode, &dummy_w, &dummy_h, &dc, &dr)) { printf("Error: --videomode must be 1, 2 or 3; using 1\n"); o->video_mode = 1; }
    if (o->fps != 60 && o->fps != 120 && o->fps != 240) { printf("Error: --fps must be 60, 120 or 240; using 120\n"); o->fps = 120; }
    if (o->ram <= 0) { printf("Error: --ram must be a positive number; using 1 MiB\n"); o->ram = 1024 * 1024; }
    if (o->smode == SCALE_FIXED && (o->scale < RT_MIN_SCALE || o->scale > RT_MAX_SCALE)) { printf("Error: --scale must be between 1.0 and 6.0; using auto\n"); o->smode = SCALE_AUTO; }
}

// ---- helpers ----------------------------------------------------------------------------------
static void dump_ram_serial(void) {
    printf("Quartz: RAM dump (%d bytes), 'xxd -r' compatible:\n", vm.ram_size);
    static const char hex[] = "0123456789abcdef";
    for (int a = 0; a < vm.ram_size; a += 16) {
        int zero = 1;
        for (int i = 0; i < 16 && a + i < vm.ram_size; i++) if (vm.ram[a + i]) { zero = 0; break; }
        if (zero) continue;                                  // skip all-zero lines (xxd -r leaves zeros)
        char line[80]; int n = 0;
        n += snprintf(line, sizeof(line), "%08x: ", a);
        for (int i = 0; i < 16 && a + i < vm.ram_size; i++) { line[n++] = hex[vm.ram[a + i] >> 4]; line[n++] = hex[vm.ram[a + i] & 15]; if (i & 1) line[n++] = ' '; }
        line[n++] = '\n'; line[n] = 0;
        for (int i = 0; line[i]; i++) putchar(line[i]);
    }
    printf("Quartz: end of RAM dump\n");
}

static void attach_disks(const options_t *o) {
    int claimed[4] = { 0 };
    static const char *const names[4] = { "pm", "ps", "sm", "ss" };
    for (int s = 0; s < 2; s++)                              // explicit ATA choices first
        for (int i = 0; i < 4; i++) if (o->disk[s] && !strcmp(o->disk[s], names[i])) claimed[i] = 1;

    int next = 1;                                            // auto: skip the primary master (boot disk)
    for (int slot = 0; slot < 2; slot++) {
        const char *spec = o->disk[slot];
        if (spec && !strcmp(spec, "none")) continue;
        if (!spec) {
            while (next < 4 && (!ata_present(next) || claimed[next])) next++;
            if (next >= 4) continue;
            spec = names[next++];
        }
        if (!vm_attach_disk(&vm, slot, spec)) printf("Quartz: failed to attach disk %d ('%s'), continuing without it\n", slot, spec);
    }
}


void kernel_main(uint32_t magic, multiboot_info_t *mbi) {
    init_serial();
    printf("\nQUARTZ86 (The Computer, bare metal) - Version %s [%d]\n", VERSION, RUNTIME_VERSION);
    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) { kprintf("not booted by a Multiboot loader (magic %x)\n", magic); vga_text_fatal("quartz86: needs a Multiboot loader (GRUB)"); abort(); }

    boot_parse(mbi);
    init_gdt();
    init_pic();
    init_idt();
    mem_init();
    init_timer();
    irq_enable();
    timer_calibrate();
    rtc_init();
    srand((unsigned)(rdtsc() ^ (uint64_t)rtc_epoch_ms()));   // quartz.c seeded rand() with time(NULL)

    if (!fb_init(&g_fb)) {
        kprintf("no linear framebuffer available\n");
        vga_text_fatal("quartz86: no graphics framebuffer (GRUB could not set a VBE mode)");
        abort();
    }
    kprintf("fb: %ux%u %u bpp via %s\n", g_fb.width, g_fb.height, g_fb.bpp, g_fb.source);

    init_ps2();
    ata_init();

    options_t opt;
    parse_options(&opt, boot_info.cmdline);

    RunCtx *rt = runtime_create(&g_fb, opt.video_mode, opt.smode, opt.scale, opt.fps, opt.cursor);
    if (!rt) { kprintf("runtime init failed\n"); abort(); }

    vm_init(&vm);
    vm.create(&vm, opt.ram, "program", rt);
    int boot_failed = !vm.running;
    if (!boot_failed) attach_disks(&opt);

    int paused = 0, halt_reported = 0;
    uint64_t next_us = timer_us(), last_present_us = 0;

    if (boot_failed) {
        runtime_osd(rt, "QUARTZ86: failed to start the VM", "no/invalid program module. Ctrl+Alt+Del reboots.", 0);
    }

    for (;;) {
        // ---- host shortcuts (same keys as the raylib build) --------------------------------------
        uint32_t hk = kbd_take_hotkeys();
        if (hk) {
            char msg[48];
            if (hk & (1u << HK_PGUP)) {
                runtime_zoom(rt, +0.1f);
            }
            if (hk & (1u << HK_PGDN)) {
                runtime_zoom(rt, -0.1f);
            }
            if ((hk & (1u << HK_P)) && !boot_failed) {
                paused = !paused;
                if (paused) runtime_osd(rt, "PAUSED   (Ctrl+Alt+P to resume)", NULL, 0); else runtime_osd_clear(rt);
            }
            if ((hk & (1u << HK_R)) && !boot_failed) {
                vm.reset(&vm, &vm.prog);
                vm.running = 1;
                runtime_clear_all(rt);
                paused = 0; halt_reported = 0;
                runtime_osd_clear(rt);
            }
            if (hk & (1u << HK_S)) {
                int mode, w, h, fps; float sc;
                runtime_get_video(rt, &mode, &w, &h, &sc, &fps);
                fps = (fps == 60) ? 120 : (fps == 120) ? 240 : 60;
                runtime_set_fps(rt, fps);
                snprintf(msg, sizeof(msg), "FPS: %d", fps);
                runtime_osd(rt, msg, NULL, 1200);
            }
            if (hk & (1u << HK_DEL)) machine_reboot();
            if (hk & (1u << HK_END)) machine_poweroff();
        }

        // ---- run the VM for one frame ----------------------------------------------------------------
        if (!paused && vm.running) {
            vm.vsync_yield = 0;
            for (int i = 0; i < INSTRUCTIONS_PER_FRAME && vm.running; i++) {
                vm.step(&vm);
                if (vm.vsync_yield) break;
            }
        }
        if (!boot_failed && !vm.running && !halt_reported) {      // "the window closes" on a real host
            halt_reported = 1;
            const char *last = klog_last_line();
            int fault = strncmp(last, "VM: fault", 9) == 0;
            runtime_osd(rt, fault ? "QUARTZ86: VM FAULT - halted" : "QUARTZ86: VM halted",
                        fault ? last : "Ctrl+Alt+R restarts, Ctrl+Alt+Del reboots", 0);
            kprintf("VM stopped\n");
            if (opt.dump_serial) dump_ram_serial();
        }

        // ---- present --------------------------------------------------------------------------------------
        uint64_t t_us = timer_us();
        runtime_tick(rt, timer_ms());
        if (t_us - last_present_us >= PRESENT_INTERVAL_US) {
            runtime_present(rt);
            last_present_us = timer_us();
        }

        // ---- frame pacing -------------------------------------------------------------------------------
        int mode, w, h, fps; float sc;
        runtime_get_video(rt, &mode, &w, &h, &sc, &fps);
        uint64_t period = (vm.running && !paused) ? 1000000u / (uint32_t)(fps > 0 ? fps : 60) : 20000u;
        next_us += period;
        uint64_t cur = timer_us();
        if (next_us + 2 * period < cur) next_us = cur;          // fell far behind: resync instead of racing
        timer_wait_until_us(next_us);
    }
}
