/*
 * the crisp kernel — mouse drivers
 *
 * SE/Classic: ADB address 3, register 0 (button + 7-bit X/Y deltas).
 * Mac Plus: quadrature on SCC DCD (X1/Y1) and VIA PB4/PB5 (X2/Y2),
 * button on VIA PB3 (active low).
 *
 * Snow Absolute mode writes Mac OS low-memory globals; we also consume
 * those so the existing .snoww workspaces can point without a Mac OS ROM
 * mouse driver. Relative hardware mode is the real path.
 */
#include "gui.h"
#include "radius.h"

#define ADDR_MTEMP_Y    0x0828UL
#define ADDR_MTEMP_X    0x082AUL
#define ADDR_RAWMOUSE_Y 0x082CUL
#define ADDR_RAWMOUSE_X 0x082EUL
#define ADDR_CRSRNEW    0x08CEUL

static bool     g_use_adb;
static int16_t  g_x;
static int16_t  g_y;
static int16_t  g_posted_x;
static int16_t  g_posted_y;
static uint16_t g_buttons;
static uint16_t g_prev_buttons;
static uint32_t g_event_tick;

#define MOUSE_EDGE_Q 8
typedef struct {
    int16_t  x;
    int16_t  y;
    uint16_t buttons;
    uint32_t tick;
} mouse_edge_t;
static mouse_edge_t g_edge_q[MOUSE_EDGE_Q];
static uint8_t      g_edge_n;
static uint8_t  g_plus_x;
static uint8_t  g_plus_y;
static uint16_t g_fb_w = MAC_FB_WIDTH;
static uint16_t g_fb_h = MAC_FB_HEIGHT;
static int      g_speed = 1; /* 0=slow, 1=normal, 2=fast, 3=faster */
/* Byte 1 bit 7 is the second button only after it has been seen released.
 * Classic 1-button mice leave it set; Snow's 1-button mouse leaves it clear. */
static uint8_t  g_adb_btn2_seen_up;
static int32_t  g_wheel_pending;

static int scale_delta(int d)
{
    if (g_speed <= 0) {
        if (d > 1)
            return d / 2;
        if (d < -1)
            return d / 2;
        return d;
    }
    if (g_speed == 1)
        return d;
    if (g_speed == 2)
        return d + d / 2;
    return d * 2;
}

static void clamp_pos(void)
{
    if (g_x < 0)
        g_x = 0;
    if (g_y < 0)
        g_y = 0;
    if (g_x >= (int16_t)g_fb_w)
        g_x = (int16_t)(g_fb_w - 1U);
    if (g_y >= (int16_t)g_fb_h)
        g_y = (int16_t)(g_fb_h - 1U);
}

static int signed7(uint8_t v)
{
    int d = (int)(v & 0x7F);
    if (d & 0x40)
        d -= 128;
    return d;
}

static uint8_t scc_rr0(uint8_t ch_ctl)
{
    uint8_t v;
    SCC_WR(ch_ctl) = 0;
    if (arch_is_68020())
        (void)VIA_IFR;
    else
        __asm__ __volatile__("nop; nop");
    v = SCC_RD(ch_ctl);
    if (arch_is_68020())
        (void)VIA_IFR;
    else
        __asm__ __volatile__("nop; nop");
    return v;
}

static void plus_decode(uint8_t *state, uint8_t now, int *delta)
{
    uint8_t prev = *state;
    uint8_t change = (uint8_t)(prev ^ now);
    if (change & 1) {
        /* X1/Y1 changed */
        if (((now & 1) << 1) == (now & 2))
            (*delta)--;
        else
            (*delta)++;
    }
    if (change & 2) {
        if (((now & 1) << 1) != (now & 2))
            (*delta)--;
        else
            (*delta)++;
    }
    *state = now;
}

static void poll_plus(void)
{
    uint8_t via = VIA_ORB;
    uint8_t scc_a = scc_rr0(SCC_A_CTL);
    uint8_t scc_b = scc_rr0(SCC_B_CTL);
    uint8_t xbits = 0;
    uint8_t ybits = 0;
    int dx = 0;
    int dy = 0;

    /* Button: VIA PB3, 0 = down */
    if (via & 0x08)
        g_buttons &= (uint16_t)~1U;
    else
        g_buttons |= 1U;

    /* X1 = SCC A DCD (bit 3), X2 = VIA PB4 */
    if (scc_a & 0x08)
        xbits |= 1;
    if (via & 0x10)
        xbits |= 2;
    /* Y1 = SCC B DCD, Y2 = VIA PB5 */
    if (scc_b & 0x08)
        ybits |= 1;
    if (via & 0x20)
        ybits |= 2;

    plus_decode(&g_plus_x, xbits, &dx);
    plus_decode(&g_plus_y, ybits, &dy);
    dx = scale_delta(dx);
    dy = scale_delta(dy);
    /* Snow: positive host Y is up; screen Y grows downward */
    g_x = (int16_t)(g_x + dx);
    g_y = (int16_t)(g_y - dy);
    clamp_pos();
}

static void poll_snow_absolute(void)
{
    volatile uint8_t *crsr_new = (volatile uint8_t *)ADDR_CRSRNEW;
    if (*crsr_new) {
        int16_t y = *(volatile int16_t *)ADDR_MTEMP_Y;
        int16_t x = *(volatile int16_t *)ADDR_MTEMP_X;
        g_x = x;
        g_y = y;
        clamp_pos();
        *crsr_new = 0;
    }
}

static int signed8(uint8_t v)
{
    int d = (int)v;
    if (d & 0x80)
        d -= 256;
    return d;
}

void mouse_adb_report(const uint8_t *data, int len)
{
    mouse_adb_report_ex(data, len, 0);
}

void mouse_adb_report_ex(const uint8_t *data, int len, int wheel_mode)
{
    int dx, dy;
    uint16_t buttons = 0;

    if (!data || len < 2)
        return;
    /* Classic: byte0 bit7 = left (0=down), bits6-0 = Y;
     * byte1 bits6-0 = X. Byte1 bit7 is reserved on 1-button mice and is
     * the second button only after a report has shown it released (1).
     * Snow leaves that bit clear, so treating 0 as right-down made every
     * first click open the context menu. Handler 4 adds later button bytes. */
    if (!(data[0] & 0x80))
        buttons |= UI_BTN_LEFT;
    if (data[1] & 0x80)
        g_adb_btn2_seen_up = 1;
    if (g_adb_btn2_seen_up && !(data[1] & 0x80))
        buttons |= UI_BTN_RIGHT;
    if (len >= 3) {
        if (!(data[2] & 0x80))
            buttons |= UI_BTN_MIDDLE;
        if (!(data[2] & 0x08))
            buttons |= 8U;
    }
    if (len >= 4) {
        if (wheel_mode) {
            int wheel = signed8(data[3]);
            if (wheel)
                mouse_add_wheel(wheel);
        } else {
            if (!(data[3] & 0x80))
                buttons |= 16U;
            if (!(data[3] & 0x08))
                buttons |= 32U;
        }
    }
    g_buttons = buttons;
    dy = scale_delta(signed7(data[0]));
    dx = scale_delta(signed7(data[1]));
    g_x = (int16_t)(g_x + dx);
    g_y = (int16_t)(g_y + dy);
    clamp_pos();
}

void mouse_add_wheel(int delta)
{
    if (!delta)
        return;
    /* ADB reports arrive from the shift-register interrupt. Keep the
     * accumulated wheel delta here and dispatch it from mouse_poll_tick()
     * so UI event queue access stays in the normal polling path. */
    int32_t next = g_wheel_pending + delta;
    if (next > 1000)
        next = 1000;
    if (next < -1000)
        next = -1000;
    g_wheel_pending = next;
}

void mouse_init(bool use_adb)
{
    fb_info_t fb;
    g_use_adb = use_adb;
    fb_console_get_fb(&fb);
    if (fb.width)
        g_fb_w = fb.width;
    if (fb.height)
        g_fb_h = fb.height;
    g_x = (int16_t)(g_fb_w / 2U);
    g_y = (int16_t)(g_fb_h / 2U);
    g_posted_x = g_x;
    g_posted_y = g_y;
    g_buttons = 0;
    g_prev_buttons = 0;
    g_edge_n = 0;
    g_event_tick = 0;
    g_adb_btn2_seen_up = 0;
    g_wheel_pending = 0;
    /* Snow Absolute mode waits for RawMouse == (15, 15) before enabling
     * coordinate injection. Seed it if low memory was cleared. */
    if (*(volatile uint16_t *)ADDR_RAWMOUSE_Y == 0 &&
        *(volatile uint16_t *)ADDR_RAWMOUSE_X == 0) {
        *(volatile uint16_t *)ADDR_RAWMOUSE_Y = 15;
        *(volatile uint16_t *)ADDR_RAWMOUSE_X = 15;
    }
    if (!use_adb) {
        uint8_t via = VIA_ORB;
        uint8_t scc_a = scc_rr0(SCC_A_CTL);
        uint8_t scc_b = scc_rr0(SCC_B_CTL);
        g_plus_x = 0;
        g_plus_y = 0;
        if (scc_a & 0x08)
            g_plus_x |= 1;
        if (via & 0x10)
            g_plus_x |= 2;
        if (scc_b & 0x08)
            g_plus_y |= 1;
        if (via & 0x20)
            g_plus_y |= 2;
    }
}

void mouse_poll_tick(void)
{
    static volatile int in_poll;
    static volatile int pending;
    uint16_t sr;

    /* VBL and the GUI wait loop both poll. Nested outline updates leave
     * the old dither behind, and a button-up that arrives mid-draw must
     * still be delivered after the current poll finishes. */
    sr = irq_save();
    if (in_poll) {
        pending = 1;
        irq_restore(sr);
        return;
    }
    in_poll = 1;
    irq_restore(sr);

    do {
        pending = 0;
        if (!g_use_adb)
            poll_plus();
        poll_snow_absolute();

        if (g_wheel_pending != 0) {
            int32_t wheel = g_wheel_pending;
            g_wheel_pending = 0;
            if (!ui_is_busy_blocking())
                ui_on_wheel(g_x, g_y, (int)wheel);
        }

        if (ui_is_busy_blocking()) {
            g_edge_n = 0;
            g_posted_x = g_x;
            g_posted_y = g_y;
            g_prev_buttons = g_buttons;
            break;
        }

        /* Keep every button down/up while a draw holds the GUI lock.
         * The old path only remembered the latest state, so a double-click
         * that landed during the first click's redraw collapsed to nothing. */
        {
            uint16_t seen = g_edge_n ? g_edge_q[g_edge_n - 1].buttons : g_prev_buttons;
            if (g_buttons != seen) {
                if (g_edge_n < MOUSE_EDGE_Q) {
                    g_edge_q[g_edge_n].x = g_x;
                    g_edge_q[g_edge_n].y = g_y;
                    g_edge_q[g_edge_n].buttons = g_buttons;
                    g_edge_q[g_edge_n].tick = via_get_ticks();
                    g_edge_n++;
                } else {
                    g_edge_q[MOUSE_EDGE_Q - 1].x = g_x;
                    g_edge_q[MOUSE_EDGE_Q - 1].y = g_y;
                    g_edge_q[MOUSE_EDGE_Q - 1].buttons = g_buttons;
                    g_edge_q[MOUSE_EDGE_Q - 1].tick = via_get_ticks();
                }
            }
        }

        if (ui_gui_defer_mouse())
            break;

        while (g_edge_n > 0) {
            mouse_edge_t edge = g_edge_q[0];
            uint8_t i;
            int moved = (edge.x != g_posted_x || edge.y != g_posted_y);

            for (i = 1; i < g_edge_n; i++)
                g_edge_q[i - 1] = g_edge_q[i];
            g_edge_n--;
            g_event_tick = edge.tick;
            ui_on_mouse(edge.x, edge.y, edge.buttons, moved, 1);
            g_posted_x = edge.x;
            g_posted_y = edge.y;
            g_prev_buttons = edge.buttons;
        }

        while (g_x != g_posted_x || g_y != g_posted_y ||
               g_buttons != g_prev_buttons) {
            int16_t x = g_x;
            int16_t y = g_y;
            uint16_t buttons = g_buttons;
            int moved = (x != g_posted_x || y != g_posted_y);
            int changed = (buttons != g_prev_buttons);

            g_event_tick = via_get_ticks();
            ui_on_mouse(x, y, buttons, moved, changed);
            g_posted_x = x;
            g_posted_y = y;
            g_prev_buttons = buttons;
        }
    } while (pending);
    in_poll = 0;
}

void mouse_flush(void)
{
    uint16_t sr = irq_save();
    g_wheel_pending = 0;
    g_edge_n = 0;
    g_posted_x = g_x;
    g_posted_y = g_y;
    g_prev_buttons = g_buttons;
    irq_restore(sr);
}

void mouse_get(mouse_state_t *out)
{
    if (!out)
        return;
    out->x = g_x;
    out->y = g_y;
    out->buttons = g_buttons;
}

int16_t mouse_x(void) { return g_x; }
int16_t mouse_y(void) { return g_y; }
uint16_t mouse_buttons(void) { return g_buttons; }
uint32_t mouse_event_ticks(void)
{
    return g_event_tick ? g_event_tick : via_get_ticks();
}

int mouse_set_speed(int speed)
{
    if (speed < 0 || speed > 3)
        return -1;
    g_speed = speed;
    return 0;
}

int mouse_get_speed(void)
{
    return g_speed;
}
