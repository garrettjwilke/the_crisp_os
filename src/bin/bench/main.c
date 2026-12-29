/*
 * /bin/bench — 68k CPU, RAM, ASM string/mem, snprintf, TRAP #1 & crispfs benchmark
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static int bench_ui_phase(int win, int enabled, int frames, int mode)
{
    uint32_t t0;
    int f, j;

    ui_draw_batch_set(enabled);
    ui_frame_begin();
    t0 = get_ticks();
    for (f = 0; f < frames; f++) {
        if (ui_win_begin_draw(win) == 0) {
            for (j = 0; j < 12; j++) {
                gfx_rect_t r = { 4, (int16_t)(4 + j * 10), 220, 9 };
                char row[24];
                if (mode != 1) {
                    gfx_fill_rect(&r, (uint32_t)((f + j) & 1));
                }
                if (mode != 0) {
                    snprintf(row, sizeof(row), "frame %02d row %02d", f, j);
                    gfx_draw_text(6, 5 + j * 10, row);
                }
            }
            ui_win_end_draw();
        }
    }
    ui_frame_end();
    return (int)(get_ticks() - t0);
}

static void bench_ui(void)
{
    ui_win_desc_t d;
    ui_perf_t a, b;
    int win, dt_off, dt_on, mode;
    const int frames = 30;
    static const char *const names[3] = { "fills", "text", "mixed" };

    if (ui_init() != 0) {
        printf("  UI benchmark: ui_init failed\n");
        return;
    }
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_BORDER;
    d.x = 20;
    d.y = 20;
    d.w = 232;
    d.h = 132;
    d.title = "bench";
    win = ui_win_create(&d);
    if (win <= 0) {
        printf("  UI benchmark: window create failed\n");
        ui_shutdown();
        return;
    }
    /* Warm caches and glyph blitters before measuring. */
    bench_ui_phase(win, 0, 2, 2);

    for (mode = 0; mode < 3; mode++) {
        int prims = mode == 2 ? 720 : 360;
        ui_perf_get(&a);
        dt_off = bench_ui_phase(win, 0, frames, mode);
        ui_perf_get(&b);
        printf("  UI %-5s unbatched: %u ticks, %u TRAPs, %d prims\n",
               names[mode], dt_off,
               (unsigned)(b.api_calls - a.api_calls), prims);

        ui_perf_get(&a);
        dt_on = bench_ui_phase(win, 1, frames, mode);
        ui_perf_get(&b);
        printf("  UI %-5s batched:   %u ticks, %u TRAPs, %u batches, %u prims\n",
               names[mode], dt_on,
               (unsigned)(b.api_calls - a.api_calls),
               (unsigned)(b.batches - a.batches),
               (unsigned)(b.batch_prims - a.batch_prims));
    }

    ui_draw_batch_set(1);
    ui_win_destroy(win);
    ui_shutdown();
}

int main(int argc, char **argv)
{
    printf("the crisp 68k benchmark (pid=%d)...\n", getpid());

    if (argc > 1 && strcmp(argv[1], "--ui") == 0) {
        bench_ui();
        return 0;
    }

    /* 1. Integer loop */
    uint32_t t0 = get_ticks();
    volatile uint32_t acc = 0;
    for (uint32_t i = 0; i < 100000U; i++)
        acc += i;
    uint32_t dt_cpu = get_ticks() - t0;

    /* 2. 64 KB alloc + write */
    uint32_t t1 = get_ticks();
    uint8_t *buf = (uint8_t *)malloc(65536U);
    if (buf) {
        uint32_t *wbuf = (uint32_t *)buf;
        for (uint32_t i = 0; i < 16384U; i++)
            wbuf[i] = i;
    }
    uint32_t dt_mem = get_ticks() - t1;

    /* 3. memcpy / memset / memmove / memcmp */
    uint32_t dt_mc = 0, dt_ms = 0, dt_mm = 0, dt_cmp = 0, dt_small = 0;
    if (buf) {
        uint8_t *a = buf;
        uint8_t *b = buf + 32768U;

        uint32_t ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memset(a, 0xA5, 32768U);
        dt_ms = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memcpy(b, a, 32768U);
        dt_mc = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memmove(a + 4, a, 32760U);
        dt_mm = get_ticks() - ts;

        ts = get_ticks();
        volatile int cmp_sum = 0;
        for (int i = 0; i < 64; i++)
            cmp_sum += memcmp(a, b, 32768U);
        dt_cmp = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 20000; i++)
            memcpy(b + (i & 14), a + (i & 14), 16U);
        dt_small = get_ticks() - ts;
    }

    /* 4. snprintf decimal & hex formatting */
    uint32_t t_fmt = get_ticks();
    char tmp[64];
    for (uint32_t i = 0; i < 2000U; i++)
        snprintf(tmp, sizeof(tmp), "%u %d %x", i * 12345U, -(int)i, i * 0x123U);
    uint32_t dt_fmt = get_ticks() - t_fmt;

    /* 5. TRAP #1 dispatch throughput */
    uint32_t t_trap = get_ticks();
    volatile int vsum = 0;
    for (int i = 0; i < 20000; i++)
        vsum += crisp_api_version();
    uint32_t dt_trap = get_ticks() - t_trap;

    /* 6. crispfs 32 KB write + read + unlink */
    uint32_t dt_fwr = 0, dt_frd = 0;
    if (buf) {
        int fd;
        uint32_t tf = get_ticks();
        fd = open("/tmp/.bench_io", O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (fd >= 0) {
            write(fd, buf, 32768U);
            close(fd);
        }
        dt_fwr = get_ticks() - tf;

        tf = get_ticks();
        fd = open("/tmp/.bench_io", O_RDONLY, 0);
        if (fd >= 0) {
            read(fd, buf + 32768U, 32768U);
            close(fd);
        }
        dt_frd = get_ticks() - tf;
        unlink("/tmp/.bench_io");
        free(buf);
    }

    printf("  100k int loop:   %u ticks\n", dt_cpu);
    printf("  64KB alloc+wr:   %u ticks\n", dt_mem);
    printf("  memset 64x32KB:  %u ticks\n", dt_ms);
    printf("  memcpy 64x32KB:  %u ticks\n", dt_mc);
    printf("  memmove 64x32KB: %u ticks\n", dt_mm);
    printf("  memcmp 64x32KB:  %u ticks\n", dt_cmp);
    printf("  memcpy 20kx16B:  %u ticks\n", dt_small);
    printf("  snprintf 2000x:  %u ticks\n", dt_fmt);
    printf("  TRAP#1 20000x:   %u ticks\n", dt_trap);
    printf("  crispfs 32KB wr: %u ticks\n", dt_fwr);
    printf("  crispfs 32KB rd: %u ticks\n", dt_frd);
    return 0;
}
