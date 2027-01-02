/*
 * the crisp kernel — Macintosh keyboard driver (ADB on SE/Classic + VIA on Plus)
 *
 * Translates Mac keycodes directly into ASCII in a 64-byte ring buffer.
 * Also accepts polled SCC Channel A serial input in kbd_getc().
 */
#include "crisp.h"
#include "floppy.h"
#include "proc.h"
#include "netif.h"
#include "gui.h"

#define KBD_RING_SIZE 64
#define KBD_GUI_QDEPTH 32

typedef struct {
    uint16_t key;
    uint16_t mods;
    uint8_t  up;
} kbd_gui_ev_t;

static volatile char     g_ring[KBD_RING_SIZE];
static volatile uint8_t  g_head;
static volatile uint8_t  g_tail;
static bool              g_use_adb;

static kbd_gui_ev_t      g_guiq[KBD_GUI_QDEPTH];
static volatile uint8_t  g_gui_head;
static volatile uint8_t  g_gui_tail;

/* Modifier & key-repeat state */
static bool     g_shift;
static bool     g_caps;
static bool     g_ctrl;
static bool     g_cmd;
static bool     g_opt;
static bool     g_rep_active;
static uint8_t  g_rep_keycode;
static uint32_t g_rep_next_tick;

#define KBD_REP_DELAY 24U  /* ~400 ms before repeat starts */
#define KBD_REP_RATE   3U  /* ~20 chars/sec repeat rate */

/* Mac keycode (0x00..0x3F) -> unshifted ASCII */
static const char mac_ascii_lo[64] = {
    /* 0x00 */ 'a', 's', 'd', 'f', 'h', 'g', 'z', 'x',
    /* 0x08 */ 'c', 'v',  0 , 'b', 'q', 'w', 'e', 'r',
    /* 0x10 */ 'y', 't', '1', '2', '3', '4', '6', '5',
    /* 0x18 */ '=', '9', '7', '-', '8', '0', ']', 'o',
    /* 0x20 */ 'u', '[', 'i', 'p', '\n','l', 'j', '\'',
    /* 0x28 */ 'k', ';', '\\',',', '/', 'n', 'm', '.',
    /* 0x30 */ '\t',' ', '`', '\b','\n',0x1B, 0 ,  0 ,
    /* 0x38 */  0 ,  0 ,  0 ,  0 ,  0 ,  0 ,  0 ,  0
};

/* Mac keycode (0x00..0x3F) -> shifted ASCII */
static const char mac_ascii_hi[64] = {
    /* 0x00 */ 'A', 'S', 'D', 'F', 'H', 'G', 'Z', 'X',
    /* 0x08 */ 'C', 'V',  0 , 'B', 'Q', 'W', 'E', 'R',
    /* 0x10 */ 'Y', 'T', '!', '@', '#', '$', '^', '%',
    /* 0x18 */ '+', '(', '&', '_', '*', ')', '}', 'O',
    /* 0x20 */ 'U', '{', 'I', 'P', '\n','L', 'J', '"',
    /* 0x28 */ 'K', ':', '|', '<', '?', 'N', 'M', '>',
    /* 0x30 */ '\t',' ', '~', '\b','\n',0x1B, 0 ,  0 ,
    /* 0x38 */  0 ,  0 ,  0 ,  0 ,  0 ,  0 ,  0 ,  0
};

static void ring_push(char c)
{
    uint8_t next = (g_head + 1U) & (KBD_RING_SIZE - 1U);
    if (next != g_tail) {
        g_ring[g_head] = c;
        g_head = next;
    }
}

static void push_str(const char *s)
{
    while (*s)
        ring_push(*s++);
}

uint16_t kbd_mods(void)
{
    uint16_t mods = 0;
    if (g_shift)
        mods |= UI_MOD_SHIFT;
    if (g_ctrl)
        mods |= UI_MOD_CTRL;
    if (g_cmd)
        mods |= UI_MOD_CMD;
    if (g_opt)
        mods |= UI_MOD_OPT;
    return mods;
}

static void gui_push(uint16_t key, int up)
{
    uint8_t next = (uint8_t)((g_gui_head + 1U) % KBD_GUI_QDEPTH);
    if (next == g_gui_tail)
        return;
    g_guiq[g_gui_head].key = key;
    g_guiq[g_gui_head].mods = kbd_mods();
    g_guiq[g_gui_head].up = up ? 1 : 0;
    g_gui_head = next;
    /* Waiting GUI apps sleep up to a second. Wake them now or typing lags. */
    if (ui_gui_active())
        ui_wake_waiters();
}

int kbd_gui_pending(void)
{
    return g_gui_head != g_gui_tail;
}

static char mac_to_ascii(uint8_t keycode)
{
    char c;

    if (keycode >= 64)
        return 0;
    c = g_shift ? mac_ascii_hi[keycode] : mac_ascii_lo[keycode];
    if (!c)
        return 0;
    if (g_caps && !g_shift && c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    return c;
}

static void emit_gui_key(uint8_t keycode, int up)
{
    char c;

    if (keycode >= 0x3B && keycode <= 0x3E) {
        static const uint16_t arrow_key[4] = {
            UI_KEY_LEFT, UI_KEY_RIGHT, UI_KEY_DOWN, UI_KEY_UP
        };
        gui_push(arrow_key[keycode - 0x3B], up);
        return;
    }

    switch (keycode) {
    case 0x73: gui_push(UI_KEY_HOME, up); return;
    case 0x77: gui_push(UI_KEY_END,  up); return;
    case 0x75: gui_push(UI_KEY_DEL,  up); return;
    case 0x74: gui_push(UI_KEY_PGUP, up); return;
    case 0x79: gui_push(UI_KEY_PGDN, up); return;
    case 0x67: gui_push(UI_KEY_F11,  up); return;
    case 0x41: c = '.';  break;
    case 0x43: c = '*';  break;
    case 0x45: c = '+';  break;
    case 0x4B: c = '/';  break;
    case 0x4C: c = '\n'; break;
    case 0x4E: c = '-';  break;
    case 0x51: c = '=';  break;
    case 0x52: c = '0';  break;
    case 0x53: c = '1';  break;
    case 0x54: c = '2';  break;
    case 0x55: c = '3';  break;
    case 0x56: c = '4';  break;
    case 0x57: c = '5';  break;
    case 0x58: c = '6';  break;
    case 0x59: c = '7';  break;
    case 0x5B: c = '8';  break;
    case 0x5C: c = '9';  break;
    default:
        c = mac_to_ascii(keycode);
        break;
    }

    if (!c)
        return;
    /* GUI keeps Command distinct from Ctrl and does not fold Cmd into control chars. */
    if (!up && g_ctrl && !g_cmd) {
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 1);
        else if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 1);
    }
    gui_push((uint16_t)(uint8_t)c, up);
}

static void emit_mac_key(uint8_t keycode)
{
    if (ui_gui_active()) {
        emit_gui_key(keycode, 0);
        return;
    }

    /* Mac arrow keys -> standard VT100 escape sequences */
    if (keycode >= 0x3B && keycode <= 0x3E) {
        static const char arrow_ch[4] = { 'D', 'C', 'B', 'A' }; /* L, R, D, U */
        ring_push(0x1B);
        ring_push('[');
        ring_push(arrow_ch[keycode - 0x3B]);
        return;
    }

    /* Navigation & editing keys (Home, End, Forward Delete, PageUp/Down) */
    switch (keycode) {
    case 0x73: push_str("\x1b[H");  return; /* Home */
    case 0x77: push_str("\x1b[F");  return; /* End */
    case 0x75: push_str("\x1b[3~"); return; /* Forward Delete */
    case 0x74: push_str("\x1b[5~"); return; /* Page Up */
    case 0x79: push_str("\x1b[6~"); return; /* Page Down */
    /* Numeric keypad */
    case 0x41: ring_push('.');  return;
    case 0x43: ring_push('*');  return;
    case 0x45: ring_push('+');  return;
    case 0x4B: ring_push('/');  return;
    case 0x4C: ring_push('\n'); return;
    case 0x4E: ring_push('-');  return;
    case 0x51: ring_push('=');  return;
    case 0x52: ring_push('0');  return;
    case 0x53: ring_push('1');  return;
    case 0x54: ring_push('2');  return;
    case 0x55: ring_push('3');  return;
    case 0x56: ring_push('4');  return;
    case 0x57: ring_push('5');  return;
    case 0x58: ring_push('6');  return;
    case 0x59: ring_push('7');  return;
    case 0x5B: ring_push('8');  return;
    case 0x5C: ring_push('9');  return;
    default: break;
    }

    if (keycode >= 64)
        return;

    char c = g_shift ? mac_ascii_hi[keycode] : mac_ascii_lo[keycode];
    if (!c)
        return;

    if (g_caps && !g_shift && c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');

    /* TTY path: Command still acts as Ctrl so the shell keeps familiar shortcuts. */
    if (g_ctrl || g_cmd) {
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 1);
        else if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 1);
        else if (c == '[')
            c = 0x1B;
        else if (c == '\\')
            c = 0x1C;
        else if (c == ']')
            c = 0x1D;
        else if (c == '^' || c == '6')
            c = 0x1E;
        else if (c == '_' || c == '-')
            c = 0x1F;
    }

    if (c == 0x03 && proc_has_foreground() && !tty_is_raw()) {
        proc_request_sigint();
        return;
    }

    ring_push(c);
}

static void handle_mac_key(uint8_t keycode, bool key_up)
{
    keycode &= 0x7FU;

    /* Modifiers: Shift (0x38 / 0x7B), CapsLock (0x39), Ctrl (0x36 / 0x7D),
     * Cmd (0x37), Option (0x3A) */
    if (keycode == 0x38 || keycode == 0x7B) {
        g_shift = !key_up;
        return;
    }
    if (keycode == 0x39) {
        if (!key_up)
            g_caps = !g_caps;
        return;
    }
    if (keycode == 0x36 || keycode == 0x7D) {
        g_ctrl = !key_up;
        return;
    }
    if (keycode == 0x37) {
        g_cmd = !key_up;
        return;
    }
    if (keycode == 0x3A) {
        g_opt = !key_up;
        return;
    }

    if (key_up) {
        if (g_rep_active && g_rep_keycode == keycode)
            g_rep_active = false;
        if (ui_gui_active())
            emit_gui_key(keycode, 1);
        return;
    }

    emit_mac_key(keycode);
    g_rep_active = true;
    g_rep_keycode = keycode;
    g_rep_next_tick = via_get_ticks() + KBD_REP_DELAY;
}

/* =========================================================================
 * Apple Desktop Bus (Mac SE / Classic)
 * ========================================================================= */
#define ADB_CTLR_IRQ    0x08
#define ADB_ST_MASK     0x30
#define ADB_ST_CMD      0x00
#define ADB_ST_EVEN     0x10
#define ADB_ST_ODD      0x20
#define ADB_ST_IDLE     0x30
#define ACR_SR_MASK     0x1C
#define ACR_SR_IN_EXT   0x0C
#define ACR_SR_OUT_EXT  0x1C
#define ACR_SR_OUT      0x10
#define ADB_TALK(a, r)  ((uint8_t)((((a) & 0x0F) << 4) | 0x0C | ((r) & 0x03)))
#define ADB_LISTEN(a, r) ((uint8_t)((((a) & 0x0F) << 4) | 0x08 | ((r) & 0x03)))
#define ADB_TALK0(a)    ADB_TALK((a), 0)
#define ADB_DEVS        ((1U << 2) | (1U << 3)) /* keyboard (2), mouse (3) */

static enum { ADB_IDLE, ADB_SENDING, ADB_READING } adb_state;
static uint8_t  adb_reply[8];
static int      adb_len;
static bool     adb_timeout;
static bool     adb_srq;
static uint8_t  adb_sent;
static uint8_t  adb_last_cmd;
static uint8_t  adb_last_talk = ADB_TALK0(2);
static uint8_t  adb_poll_cmd  = ADB_TALK0(2);
static uint32_t adb_last_tick;
static uint8_t  adb_poll_turn;
static volatile uint8_t adb_pause_req;
static volatile uint8_t adb_paused;

/* open-wombat ADB extension (private mouse handler 0x77). */
#define ADB_OW_HANDLER        0x77u
#define ADB_OW_CMD_GAP_US     6000u
#define ADB_OW_BASIC_WRITE_V1 1u
#define ADB_OW_PROTOCOL_V1    1u
#define ADB_OW_PROTOCOL_V2    2u
#define ADB_OW_PROTOCOL_V3    3u
#define ADB_OW_V3_MAGIC       0x57u
#define ADB_OW_V3_HELLO0      0x30u
#define ADB_OW_SNAP_HDR       8
#define ADB_OW_RECORD_SIZE    40
#define ADB_OW_SNAP_SIZE      (ADB_OW_SNAP_HDR + CRISP_GP_MAX_PROFILES * ADB_OW_RECORD_SIZE)
static bool     g_ow_present;
static uint8_t  g_ow_protocol;
static uint8_t  g_ow_right_click;
static uint8_t  g_ow_scale = 1;
static uint8_t  g_ow_scroll;
static uint8_t  g_ow_host_cfg;
static uint8_t  g_ow_fw_ver;
static uint8_t  g_ow_custom;
static uint8_t  g_ow_active;
static int      g_ow_last_err;
static uint8_t  g_ow_snap[ADB_OW_SNAP_SIZE];
static uint16_t g_ow_rec_valid;

static int ow_parse_config(const uint8_t *r, int n,
                           uint8_t *right_click, uint8_t *scale,
                           uint8_t *scroll, uint8_t *host_cfg)
{
    if (n < 2)
        return 0;
    uint8_t ver = (uint8_t)(r[0] >> 4);
    if (ver != ADB_OW_PROTOCOL_V1 && ver != ADB_OW_PROTOCOL_V2)
        return 0;
    if (r[1] < 1 || r[1] > 16)
        return 0;
    *right_click = r[0] & 1U;
    *scroll = (uint8_t)((r[0] >> 1) & 1U);
    *host_cfg = (uint8_t)((r[0] >> 2) & 1U);
    *scale = r[1];
    return 1;
}

static int ow_parse_v3_status(const uint8_t *r, int n)
{
    if (n != 8 || r[0] != ADB_OW_V3_MAGIC || r[1] != ADB_OW_PROTOCOL_V3)
        return 0;
    if (r[4] < 1 || r[4] > 16)
        return 0;
    if (r[5] > CRISP_GP_MAX_CUSTOM)
        return 0;
    if (r[6] >= CRISP_GP_BUILTIN_COUNT + r[5])
        return 0;
    g_ow_protocol = ADB_OW_PROTOCOL_V3;
    g_ow_fw_ver = r[2];
    g_ow_right_click = r[3] & 1U;
    g_ow_scroll = (uint8_t)((r[3] >> 1) & 1U);
    g_ow_host_cfg = (uint8_t)((r[3] >> 2) & 1U);
    g_ow_scale = r[4];
    g_ow_custom = r[5];
    g_ow_active = r[6];
    return 1;
}

static uint8_t ow_crc8(const uint8_t *p, int n)
{
    uint8_t c = 0;
    int i, b;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (b = 0; b < 8; b++)
            c = (uint8_t)((c & 0x80u) ? (((unsigned)c << 1) ^ 0x07u)
                                      : ((unsigned)c << 1));
    }
    return c;
}

static uint32_t gp_record_checksum(const uint8_t *rec)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < CRISP_GP_NAME_LEN + CRISP_GP_CONTROLS; i++) {
        h ^= rec[i];
        h *= 16777619u;
    }
    return h;
}

static int ow_record_checksum_ok(const uint8_t *rec)
{
    uint32_t stored = (uint32_t)rec[36] | ((uint32_t)rec[37] << 8) |
                      ((uint32_t)rec[38] << 16) | ((uint32_t)rec[39] << 24);
    return stored == gp_record_checksum(rec);
}

static void ow_copy(uint8_t *dst, const uint8_t *src, int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
}

static void ow_clear_cache(void)
{
    g_ow_rec_valid = 0;
    g_ow_custom = 0;
    g_ow_active = 0;
}

static int ow_runtime_probe(void);

static void adb_start(uint8_t cmd)
{
    VIA_ACR |= ACR_SR_OUT;
    VIA_SR = cmd;
    VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_CMD;
    adb_sent = cmd;
    adb_state = ADB_SENDING;
    adb_timeout = false;
    adb_srq = false;
}

/* Next device to poll: keep current unless SRQ asks for the other device */
static uint8_t adb_next_poll(void)
{
    unsigned int a = adb_poll_cmd >> 4;
    if ((adb_srq && adb_last_cmd == adb_poll_cmd) || !(ADB_DEVS & (1U << a))) {
        a = (a == 2) ? 3 : 2;
    }
    return ADB_TALK0(a);
}

static void adb_deliver(void)
{
    uint8_t addr = adb_reply[0] >> 4;
    if (addr == 2) {
        for (int i = 1; i < adb_len && i < 3; i++) {
            uint8_t b = adb_reply[i];
            if (b == 0xFF || (b & 0x7F) == 0x7F)
                continue;
            handle_mac_key(b & 0x7F, (b & 0x80) != 0);
        }
    } else if (addr == 3 && adb_len >= 3) {
        mouse_adb_report_ex(&adb_reply[1], adb_len - 1, g_ow_present ? 1 : 0);
    }
}

static void adb_sr_irq(void)
{
    uint8_t status = VIA_ORB & (ADB_ST_MASK | ADB_CTLR_IRQ);
    uint8_t x;

    /* While a runtime polled transaction has autopoll paused, ignore any
     * stray shift-register interrupt instead of feeding it into the state
     * machine as a fake input report. */
    if (adb_paused) {
        (void)VIA_SR;
        VIA_IFR = VIA_INT_SR;
        return;
    }

    adb_last_tick = via_get_ticks();

    switch (adb_state) {
    case ADB_IDLE:
        x = VIA_SR;
        adb_timeout = false;
        adb_srq = false;
        if (status & ADB_CTLR_IRQ) {
            adb_len = 0;
            break;
        }
        /* Autopoll report: command byte is already in SR. */
        adb_state = ADB_READING;
        adb_reply[0] = x;
        adb_len = 1;
        VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_EVEN;
        break;

    case ADB_SENDING:
        if (status == (ADB_ST_CMD | ADB_CTLR_IRQ)) {
            adb_last_cmd  = adb_sent;
            adb_last_talk = adb_sent;
            adb_poll_cmd  = adb_sent;
            adb_reply[0]  = adb_sent;
        } else {
            /* Autopoll collision: discard mouse only; never drop keyboard keys */
            adb_reply[0] = adb_last_talk;
            if ((adb_last_talk >> 4) != 2)
                adb_timeout = true;
        }
        adb_state = ADB_READING;
        adb_len = 1;
        VIA_ACR &= ~ACR_SR_OUT;
        (void)VIA_SR;
        if ((VIA_ORB & ADB_ST_MASK) == ADB_ST_CMD)
            VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_EVEN;
        else
            VIA_ORB ^= ADB_ST_MASK;
        break;

    case ADB_READING:
        x = VIA_SR;
        if (!(status & ADB_CTLR_IRQ)) {
            if (status == ADB_ST_EVEN && adb_len == 1) {
                adb_timeout = true;
            } else if (status == ADB_ST_ODD && adb_len == 2) {
                adb_srq = true;
            } else {
                adb_state = ADB_IDLE;
                if (adb_timeout)
                    adb_len = 0;
                if (adb_len > 1)
                    adb_deliver();
                break;
            }
        }
        if (adb_len < (int)sizeof(adb_reply))
            adb_reply[adb_len++] = x;
        VIA_ORB ^= ADB_ST_MASK;
        break;
    }

    if (adb_state == ADB_IDLE) {
        if (adb_pause_req) {
            VIA_ACR &= ~ACR_SR_OUT;
            (void)VIA_SR;
            VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_IDLE;
            adb_paused = 1;
            return;
        }
        uint8_t cmd = adb_next_poll();
        if (cmd != adb_last_cmd) {
            adb_start(cmd);
        } else {
            VIA_ACR &= ~ACR_SR_OUT;
            (void)VIA_SR;
            VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_IDLE;
        }
    }
}

static void adb_poll_tick(void)
{
    uint32_t now = via_get_ticks();
    uint32_t idle_ticks = now - adb_last_tick;

    if (adb_pause_req || adb_paused) {
        if (adb_state == ADB_IDLE)
            adb_paused = 1;
        return;
    }

    if (adb_state != ADB_IDLE) {
        if (idle_ticks >= 30) { /* 500 ms watchdog recovery */
            adb_state = ADB_IDLE;
            VIA_ACR &= ~ACR_SR_OUT;
            (void)VIA_SR;
            VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_IDLE;
            adb_last_tick = now;
        }
        return;
    }

    /* Do not interrupt active hardware autopoll; only kick if bus is quiet (~50 ms).
     * If ADB_CTLR_IRQ stays stuck low for >= 500 ms while idle (e.g. an unread
     * autopoll report), recover instead of deadlocking mouse & keyboard forever. */
    if (idle_ticks < 3)
        return;
    if ((VIA_IFR & VIA_INT_SR) || !(VIA_ORB & ADB_CTLR_IRQ)) {
        if (idle_ticks < 30)
            return;
        VIA_ACR &= ~ACR_SR_OUT;
        (void)VIA_SR;
        VIA_IFR = VIA_INT_SR;
        VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_IDLE;
    }

    adb_last_tick = now;
    adb_poll_turn ^= 1U;
    adb_start(ADB_TALK0(adb_poll_turn ? 3 : 2));
}

/* =========================================================================
 * Mac Plus VIA Shift-Register Keyboard (M0110 / M0110A)
 * ========================================================================= */
#define KBD_INQUIRY     0x10
#define KBD_INSTANT     0x14
#define KBD_MODEL       0x16
#define KBD_NULL        0x7B
#define KBD_KEYPAD      0x79
#define KBD_TURN_TICKS  196U
#define KBD_PAUSE_TICKS 31250U

static enum { PK_IDLE, PK_SENDING, PK_TURN, PK_RECV, PK_PAUSE } pk_state;
static bool pk_keypad;

static void pk_t2_arm(uint16_t ticks)
{
    VIA_ACR &= ~0x20; /* T2 one-shot */
    VIA_T2CL = (uint8_t)(ticks & 0xFF);
    VIA_T2CH = (uint8_t)(ticks >> 8);
    VIA_IER = VIA_IER_SET | VIA_INT_T2;
}

static void pk_send(uint8_t cmd)
{
    pk_state = PK_SENDING;
    VIA_ACR = (VIA_ACR & ~ACR_SR_MASK) | ACR_SR_OUT_EXT;
    VIA_SR = cmd;
}

static void pk_sr_irq(void)
{
    if (pk_state == PK_SENDING) {
        (void)VIA_SR;
        pk_state = PK_TURN;
        pk_t2_arm(KBD_TURN_TICKS);
    } else if (pk_state == PK_RECV) {
        uint8_t b = VIA_SR;
        if (b == KBD_NULL) {
            pk_keypad = false;
            pk_state = PK_PAUSE;
            pk_t2_arm(KBD_PAUSE_TICKS);
        } else if (b == KBD_KEYPAD) {
            pk_keypad = true;
            pk_send(KBD_INSTANT);
        } else {
            uint8_t code = (b >> 1) & 0x3F;
            if (pk_keypad) {
                code += 0x40;
                pk_keypad = false;
            }
            handle_mac_key(code, (b & 0x80) != 0);
            pk_send(KBD_INQUIRY);
        }
    } else {
        (void)VIA_SR;
    }
}

static void pk_t2_irq(void)
{
    VIA_IER = VIA_INT_T2; /* disable T2 until next arm */
    if (pk_state == PK_TURN) {
        pk_state = PK_RECV;
        VIA_ACR = (VIA_ACR & ~ACR_SR_MASK) | ACR_SR_IN_EXT;
        (void)VIA_SR; /* starts shift-in */
    } else if (pk_state == PK_PAUSE) {
        pk_send(KBD_INQUIRY);
    }
}

/* =========================================================================
 * Public API
 * ========================================================================= */
/* Wait up to ~20 ms (15668 VIA T1 ticks at 783.36 kHz) for VIA_INT_SR.
 * Hardware-timed so 68020/68030 accelerators do not time out early. */
static int adb_wait_complete(void)
{
    uint16_t start = via_t1_count();
    while (!(VIA_IFR & VIA_INT_SR)) {
        if ((uint16_t)(start - via_t1_count()) >= 15668U)
            return -1;
    }
    return 0;
}

/* Return the transceiver to idle after a polled command, even on timeout. */
static void adb_poll_abort(void)
{
    VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_IDLE;
    VIA_ACR &= ~ACR_SR_OUT;
    (void)VIA_SR;
    VIA_IFR = VIA_INT_SR;
}

/* Drain a hardware autopoll report (ReportSent) so the transceiver returns
 * to Ready before we issue a new command. Call with IRQs masked. */
static void adb_poll_drain_report(void)
{
    int i;
    uint8_t status;

    VIA_ACR &= ~ACR_SR_OUT;
    (void)VIA_SR;
    VIA_IFR = VIA_INT_SR;
    VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_EVEN;

    for (i = 0; i < 8; i++) {
        if (adb_wait_complete() != 0)
            break;
        status = VIA_ORB & (ADB_ST_MASK | ADB_CTLR_IRQ);
        (void)VIA_SR;
        if (!(status & ADB_CTLR_IRQ)) {
            if (i == 0 || i >= 2)
                break;
            /* i == 1 (ADB_ST_ODD): PB3 low signals SRQ, keep draining. */
        }
        if (i < 7)
            VIA_ORB ^= ADB_ST_MASK;
    }
    adb_poll_abort();
}

/* Send one ADB command byte, draining any pending hardware autopoll report
 * or collision before retrying. Leaves the transceiver in ADB_ST_CMD with
 * command accepted (PB3 high) on return 0, or aborted to IDLE on -1. */
static int adb_poll_send_cmd(uint8_t cmd)
{
    int tries;

    for (tries = 0; tries < 4; tries++) {
        if ((VIA_IFR & VIA_INT_SR) || !(VIA_ORB & ADB_CTLR_IRQ)) {
            adb_poll_drain_report();
            via_delay_us(200);
        }
        VIA_ACR |= ACR_SR_OUT;
        VIA_IFR = VIA_INT_SR;
        VIA_SR = cmd;
        VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_CMD;
        if (adb_wait_complete() != 0) {
            adb_poll_abort();
            return -1;
        }
        /* PB3 high means the transceiver accepted our command; PB3 low
         * means an autopoll collision (ReportSent): drain it and retry. */
        if (VIA_ORB & ADB_CTLR_IRQ)
            return 0;
        adb_poll_drain_report();
        via_delay_us(200);
    }
    adb_poll_abort();
    return -1;
}

static int adb_poll_cmd_only(uint8_t cmd)
{
    if (adb_poll_send_cmd(cmd) != 0)
        return -1;
    adb_poll_abort();
    return 0;
}

static int adb_poll_talk(uint8_t addr, uint8_t reg, uint8_t *out, int max)
{
    int n = 0;
    uint8_t cmd = ADB_TALK(addr, reg);

    if (adb_poll_send_cmd(cmd) != 0)
        return -1;

    VIA_ACR &= ~ACR_SR_OUT;
    (void)VIA_SR;
    VIA_IFR = VIA_INT_SR;
    VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ADB_ST_EVEN;

    while (n < max) {
        uint8_t status;
        uint8_t b;
        if (adb_wait_complete() != 0)
            break;
        status = VIA_ORB & (ADB_ST_MASK | ADB_CTLR_IRQ);
        b = VIA_SR;
        if (!(status & ADB_CTLR_IRQ)) {
            if (n == 0)
                break; /* timeout: device did not reply */
            if (n >= 2)
                break; /* end of reply: no more data bytes */
            /* n == 1 (ADB_ST_ODD): PB3 low signals SRQ, NOT end of data! */
        }
        out[n++] = b;
        if (n < max)
            VIA_ORB ^= ADB_ST_MASK;
    }
    adb_poll_abort();
    return n;
}

static int adb_poll_listen(uint8_t addr, uint8_t reg, const uint8_t *data, int len)
{
    int i;
    uint8_t cmd = ADB_LISTEN(addr, reg);

    if (!data || len <= 0)
        return -1;
    if (adb_poll_send_cmd(cmd) != 0)
        return -1;

    for (i = 0; i < len; i++) {
        VIA_IFR = VIA_INT_SR;
        VIA_SR = data[i];
        VIA_ORB = (VIA_ORB & ~ADB_ST_MASK) | ((i & 1) ? ADB_ST_ODD : ADB_ST_EVEN);
        if (adb_wait_complete() != 0) {
            adb_poll_abort();
            return -1;
        }
    }
    adb_poll_abort();
    return 0;
}

/* On Mac SE, the ADB transceiver begins transmitting a Listen packet on the
 * wire only after the CPU returns to ADB_ST_IDLE. An 8-byte Listen takes
 * ~8.5 ms on the wire, so wait 4 ms + 1 ms/byte before the next command. */
static uint32_t adb_listen_gap_us(int len)
{
    uint32_t gap = 4000U + (uint32_t)len * 1000U;
    return gap > ADB_OW_CMD_GAP_US ? gap : ADB_OW_CMD_GAP_US;
}

static int adb_boot_talk(uint8_t addr, uint8_t reg, uint8_t *out, int max)
{
    int n = adb_poll_talk(addr, reg, out, max);
    via_delay_us(ADB_OW_CMD_GAP_US);
    return n;
}

static int adb_boot_listen(uint8_t addr, uint8_t reg, const uint8_t *data, int len)
{
    int rc = adb_poll_listen(addr, reg, data, len);
    via_delay_us(adb_listen_gap_us(len));
    return rc;
}

static void adb_try_extended_mouse(void)
{
    uint8_t r3[2];
    uint8_t info[8];
    uint8_t set[2];
    uint8_t r2[2];
    uint8_t orig_handler;
    int n;

    g_ow_present = false;
    g_ow_protocol = 0;
    g_ow_last_err = CRISP_WOMBAT_ERR_NOT_PRESENT;
    ow_clear_cache();

    for (int tries = 0; tries < 3; tries++) {
        n = adb_boot_talk(3, 3, r3, 2);
        if (n >= 2)
            break;
        via_delay_us(10000);
    }
    if (n < 2)
        return;
    orig_handler = r3[1] ? r3[1] : 1;
    /* Register 3 byte 0 bits 11-8 are a RANDOM value in Talk replies
     * (used for collision detection). Echoing it back in Listen would
     * move the device to a random ADB address. Write our real address. */
    set[0] = (uint8_t)((r3[0] & 0xF0U) | 3U);
    set[1] = 4; /* Apple extended mouse protocol */
    if (adb_boot_listen(3, 3, set, 2) != 0)
        return;
    n = adb_boot_talk(3, 3, r3, 2);
    /* Per Apple's ADB spec, verify register 1 really returns 8 bytes
     * before keeping handler 4; otherwise revert to the old handler. */
    if (n < 2 || r3[1] != 4 || adb_boot_talk(3, 1, info, 8) != 8) {
        set[1] = orig_handler;
        (void)adb_boot_listen(3, 3, set, 2);
        return;
    }
    /* open-wombat answers the extended info query with the OWBT signature. */
    if (info[0] != 'O' || info[1] != 'W' || info[2] != 'B' || info[3] != 'T')
        return;

    /* Select its private true-wheel handler and verify identity again. */
    set[1] = ADB_OW_HANDLER;
    if (adb_boot_listen(3, 3, set, 2) == 0) {
        int info_ok = 0;
        n = adb_boot_talk(3, 3, r3, 2);
        if (n >= 2 && r3[1] == ADB_OW_HANDLER) {
            n = adb_boot_talk(3, 1, info, 8);
            info_ok = (n == 8);
        }
        if (info_ok && info[0] == 'O' && info[1] == 'W' &&
            info[2] == 'B' && info[3] == 'T') {
            uint8_t rc, sc, sc_mode, hc;
            uint8_t hello[2] = { ADB_OW_V3_HELLO0, 0 };
            uint8_t st[8];

            g_ow_present = true;
            n = adb_boot_talk(3, 2, r2, 2);
            if (ow_parse_config(r2, n, &rc, &sc, &sc_mode, &hc)) {
                g_ow_protocol = (uint8_t)(r2[0] >> 4);
                g_ow_right_click = rc;
                g_ow_scale = sc;
                g_ow_scroll = sc_mode;
                g_ow_host_cfg = hc;
            }
            if (adb_boot_listen(3, 2, hello, 2) == 0) {
                n = adb_boot_talk(3, 2, st, 8);
                if (ow_parse_v3_status(st, n))
                    g_ow_last_err = 0;
                else if (g_ow_protocol == ADB_OW_PROTOCOL_V2)
                    g_ow_last_err = CRISP_WOMBAT_ERR_PROTOCOL;
            }
            if (!g_ow_host_cfg) {
                /* First time a smart host sees this device: turn on the
                 * true wheel and mark it configured so later explicit
                 * choices (e.g. arrow keys) are not overridden. */
                if (g_ow_protocol == ADB_OW_PROTOCOL_V3) {
                    uint8_t cfg[8];
                    int i;
                    for (i = 0; i < 8; i++)
                        cfg[i] = 0;
                    cfg[0] = 0x35;
                    cfg[2] = (uint8_t)((g_ow_right_click & 1U) | (1U << 1));
                    cfg[3] = g_ow_scale;
                    if (adb_boot_listen(3, 2, cfg, 8) == 0) {
                        g_ow_scroll = 1;
                        g_ow_host_cfg = 1;
                        n = adb_boot_talk(3, 2, st, 8);
                        (void)ow_parse_v3_status(st, n);
                    }
                } else {
                    uint8_t cfg[2];
                    cfg[0] = (uint8_t)((ADB_OW_BASIC_WRITE_V1 << 4) |
                                       (g_ow_right_click & 1U) |
                                       ((1U) << 1) | 4U);
                    cfg[1] = g_ow_scale;
                    if (adb_boot_listen(3, 2, cfg, 2) == 0) {
                        uint8_t a, b, c, d;
                        g_ow_scroll = 1;
                        g_ow_host_cfg = 1;
                        if (adb_boot_talk(3, 2, r2, 2) >= 2 &&
                            ow_parse_config(r2, 2, &a, &b, &c, &d)) {
                            g_ow_right_click = a;
                            g_ow_scale = b;
                            g_ow_scroll = c;
                            g_ow_host_cfg = d;
                        }
                    }
                }
            }
            return;
        }
    }
    /* Handler 0x77 failed: leave the verified extended handler active. */
    set[1] = 4;
    (void)adb_boot_listen(3, 3, set, 2);
}

static void adb_polled_reset_state(void)
{
    adb_state = ADB_IDLE;
    adb_timeout = false;
    adb_srq = false;
    adb_len = 0;
    adb_last_cmd = 0;
    adb_last_talk = ADB_TALK0(2);
    adb_poll_cmd = ADB_TALK0(2);
    adb_last_tick = via_get_ticks() - 4U;
    VIA_IFR = VIA_INT_SR;
}

static void adb_runtime_recover(void)
{
    uint16_t sr = irq_save();
    adb_poll_abort();
    adb_state = ADB_IDLE;
    adb_timeout = false;
    adb_srq = false;
    irq_restore(sr);
}

static void adb_runtime_end(void);
static int adb_runtime_begin(void)
{
    uint16_t sr;
    int i;
    int attempt;

    /* Ask the autopoll ISR to stop after the current transaction, then wait
     * with interrupts enabled until the ADB bus is quiescent. */
    for (attempt = 0; attempt < 2; attempt++) {
        adb_paused = 0;
        adb_pause_req = 1;
        for (i = 0; i < 1000; i++) {
            if (adb_paused)
                break;
            via_delay_us(100);
        }
        if (adb_paused)
            break;
        adb_runtime_recover();
        sr = irq_save();
        adb_paused = 1;
        irq_restore(sr);
    }
    if (!adb_paused) {
        adb_pause_req = 0;
        return 0;
    }
    /* Mask VIA_INT_SR while paused so hardware autopoll reports remain
     * latched in VIA_IFR for adb_poll_send_cmd() to drain cleanly instead of
     * being silently discarded by adb_sr_irq(). */
    sr = irq_save();
    VIA_IER = VIA_INT_SR;
    g_rep_active = false;
    adb_polled_reset_state();
    adb_paused = 1;
    irq_restore(sr);
    via_delay_us(1000);
    return 1;
}

static int adb_runtime_reset_bus(void)
{
    uint16_t sr;
    int rc;

    if (!adb_runtime_begin())
        return 0;
    sr = irq_save();
    rc = adb_poll_cmd_only(0x00);
    irq_restore(sr);
    /* Wait for the 3 ms SendReset pulse + transceiver & device reset to
     * finish BEFORE resuming autopoll! */
    via_delay_us(20000);
    adb_runtime_end();
    return rc == 0;
}

static void adb_runtime_end(void)
{
    uint16_t sr = irq_save();
    if ((VIA_IFR & VIA_INT_SR) || !(VIA_ORB & ADB_CTLR_IRQ))
        adb_poll_drain_report();
    adb_polled_reset_state();
    adb_last_tick = via_get_ticks();
    adb_pause_req = 0;
    adb_paused = 0;
    VIA_IER = VIA_IER_SET | VIA_INT_SR;
    /* Restart autopoll exactly like kbd_init does instead of letting a VBL
     * idle-kick start the first command from an arbitrary interrupt phase. */
    adb_start(ADB_TALK0(2));
    irq_restore(sr);
}

/* One polled ADB command while autopoll is paused. Interrupts are masked only
 * around the command itself; the gap lets open-wombat's main loop return to
 * its ADB receiver before the next command attention. */
static int adb_paused_talk(uint8_t addr, uint8_t reg, uint8_t *out, int max)
{
    uint16_t sr = irq_save();
    int n;
    n = adb_poll_talk(addr, reg, out, max);
    adb_polled_reset_state();
    irq_restore(sr);
    via_delay_us(2500U);
    return n;
}

static int adb_paused_listen(uint8_t addr, uint8_t reg,
                             const uint8_t *data, int len)
{
    uint16_t sr = irq_save();
    int rc;
    rc = adb_poll_listen(addr, reg, data, len);
    adb_polled_reset_state();
    irq_restore(sr);
    via_delay_us(adb_listen_gap_us(len));
    return rc;
}

static int adb_runtime_talk(uint8_t addr, uint8_t reg, uint8_t *out, int max)
{
    int n;
    if (!adb_runtime_begin())
        return 0;
    n = adb_paused_talk(addr, reg, out, max);
    adb_runtime_end();
    return n;
}

static int adb_runtime_listen(uint8_t addr, uint8_t reg,
                              const uint8_t *data, int len)
{
    int rc;
    if (!adb_runtime_begin())
        return -1;
    rc = adb_paused_listen(addr, reg, data, len);
    adb_runtime_end();
    return rc;
}

static int ow_v3_cmd_paused(uint8_t cmd, uint8_t arg)
{
    uint8_t d[8];
    int i;
    for (i = 0; i < 8; i++)
        d[i] = 0;
    d[0] = (uint8_t)((ADB_OW_PROTOCOL_V3 << 4) | (cmd & 0x0Fu));
    d[1] = arg;
    return adb_paused_listen(3, 2, d, 8);
}

static int ow_sync_status_paused(void)
{
    uint8_t st[8];
    uint8_t hello[2] = { ADB_OW_V3_HELLO0, 0 };
    uint8_t rc, scale, scroll, hc;
    int n;
    int attempt;

    for (attempt = 0; attempt < 3; attempt++) {
        n = adb_paused_talk(3, 2, st, 8);
        if (ow_parse_v3_status(st, n)) {
            g_ow_last_err = 0;
            return 1;
        }
        /* Only treat a 2-byte reply as v2. A short v3 read must not be
         * followed by a 2-byte hello: firmware would still expect 8. */
        if (n == 2 && ow_parse_config(st, n, &rc, &scale, &scroll, &hc)) {
            g_ow_protocol = (uint8_t)(st[0] >> 4);
            g_ow_right_click = rc;
            g_ow_scale = scale;
            g_ow_scroll = scroll;
            g_ow_host_cfg = hc;
            (void)adb_paused_listen(3, 2, hello, 2);
            n = adb_paused_talk(3, 2, st, 8);
            if (ow_parse_v3_status(st, n)) {
                g_ow_last_err = 0;
                return 1;
            }
            g_ow_last_err = CRISP_WOMBAT_ERR_PROTOCOL;
            return 0;
        }
        via_delay_us(ADB_OW_CMD_GAP_US);
    }
    g_ow_last_err = CRISP_WOMBAT_ERR_TRANSFER;
    return 0;
}

static int ow_read_config_retry(int attempts)
{
    int ok = 0;
    int attempt;

    if (!adb_runtime_begin())
        return 0;
    {
        uint8_t st[8];
        int n = adb_paused_talk(3, 2, st, 8);
        if (ow_parse_v3_status(st, n) && (st[3] & 0x18u) == 0) {
            g_ow_last_err = 0;
            adb_runtime_end();
            return 1;
        }
        if (n == 8) {
            uint8_t abort[8];
            int i;
            for (i = 0; i < 8; i++)
                abort[i] = 0;
            abort[0] = 0x31;
            (void)adb_paused_listen(3, 2, abort, 8);
        } else {
            static const uint8_t clr[2] = { 0x24u, 0x00u };
            (void)adb_paused_listen(3, 2, clr, 2);
        }
    }
    for (attempt = 0; attempt < attempts; attempt++) {
        if (ow_sync_status_paused()) {
            ok = 1;
            break;
        }
        if (g_ow_protocol == ADB_OW_PROTOCOL_V2 &&
            g_ow_last_err == CRISP_WOMBAT_ERR_PROTOCOL) {
            ok = 1;
            break;
        }
        via_delay_us(ADB_OW_CMD_GAP_US);
    }
    adb_runtime_end();
    return ok;
}

static int ow_reselect_handler(void)
{
    uint8_t r3[2];
    if (!adb_runtime_begin())
        return 0;
    if (adb_paused_talk(3, 3, r3, 2) >= 2) {
        uint8_t set[2];
        set[0] = (uint8_t)((r3[0] & 0xF0U) | 3U);
        set[1] = ADB_OW_HANDLER;
        (void)adb_paused_listen(3, 3, set, 2);
    }
    adb_runtime_end();
    return 1;
}

static int ow_ensure_ready(void)
{
    if (!g_ow_present)
        (void)ow_runtime_probe();
    if (!g_ow_present) {
        g_ow_last_err = CRISP_WOMBAT_ERR_NOT_PRESENT;
        return 0;
    }
    if (ow_read_config_retry(2) && g_ow_protocol == ADB_OW_PROTOCOL_V3)
        return 1;
    (void)ow_reselect_handler();
    if (ow_read_config_retry(3) && g_ow_protocol == ADB_OW_PROTOCOL_V3)
        return 1;
    if (g_ow_protocol == ADB_OW_PROTOCOL_V2)
        g_ow_last_err = CRISP_WOMBAT_ERR_PROTOCOL;
    else if (g_ow_last_err == 0)
        g_ow_last_err = CRISP_WOMBAT_ERR_TRANSFER;
    return 0;
}

static int ow_info_is_wombat(const uint8_t *info, int n)
{
    return n == 8 && info[0] == 'O' && info[1] == 'W' &&
           info[2] == 'B' && info[3] == 'T';
}

static int ow_identify_paused(void)
{
    uint8_t r3[2], info[8], set[2];
    int n;

    n = adb_paused_talk(3, 3, r3, 2);
    if (n < 2)
        return 0;
    set[0] = (uint8_t)((r3[0] & 0xF0U) | 3U);

    if (r3[1] == 4 || r3[1] == ADB_OW_HANDLER) {
        n = adb_paused_talk(3, 1, info, 8);
        if (ow_info_is_wombat(info, n) && r3[1] == ADB_OW_HANDLER)
            return 1;
    }

    set[1] = 4;
    if (adb_paused_listen(3, 3, set, 2) != 0)
        return 0;
    n = adb_paused_talk(3, 3, r3, 2);
    if (n < 2 || r3[1] != 4)
        return 0;
    n = adb_paused_talk(3, 1, info, 8);
    if (!ow_info_is_wombat(info, n))
        return 0;

    set[1] = ADB_OW_HANDLER;
    if (adb_paused_listen(3, 3, set, 2) != 0)
        return 0;
    n = adb_paused_talk(3, 3, r3, 2);
    if (n < 2 || r3[1] != ADB_OW_HANDLER)
        return 0;
    n = adb_paused_talk(3, 1, info, 8);
    return ow_info_is_wombat(info, n);
}

static int ow_runtime_probe(void)
{
    int attempt;
    int saw_mouse = 0;

    if (!adb_runtime_begin()) {
        g_ow_last_err = CRISP_WOMBAT_ERR_TRANSFER;
        return 0;
    }
    for (attempt = 0; attempt < 5; attempt++) {
        uint8_t r3[2];
        if (adb_paused_talk(3, 3, r3, 2) >= 2)
            saw_mouse = 1;
        if (ow_identify_paused()) {
            g_ow_present = true;
            break;
        }
        via_delay_us(ADB_OW_CMD_GAP_US);
    }
    adb_runtime_end();
    if (!g_ow_present) {
        g_ow_last_err = saw_mouse ? CRISP_WOMBAT_ERR_TRANSFER
                                  : CRISP_WOMBAT_ERR_NOT_PRESENT;
        ow_clear_cache();
        return 0;
    }
    if (ow_read_config_retry(2) && !g_ow_host_cfg) {
        if (g_ow_protocol == ADB_OW_PROTOCOL_V3) {
            uint8_t cfg[8];
            int i;
            for (i = 0; i < 8; i++)
                cfg[i] = 0;
            cfg[0] = 0x35;
            cfg[2] = (uint8_t)((g_ow_right_click & 1U) | (1U << 1));
            cfg[3] = g_ow_scale;
            if (adb_runtime_listen(3, 2, cfg, 8) == 0) {
                g_ow_scroll = 1;
                g_ow_host_cfg = 1;
                (void)ow_read_config_retry(1);
            }
        } else {
            uint8_t cfg[2];
            cfg[0] = (uint8_t)((ADB_OW_BASIC_WRITE_V1 << 4) |
                               (g_ow_right_click & 1U) | ((1U) << 1) | 4U);
            cfg[1] = g_ow_scale;
            if (adb_runtime_listen(3, 2, cfg, 2) == 0) {
                g_ow_scroll = 1;
                g_ow_host_cfg = 1;
                (void)ow_read_config_retry(1);
            }
        }
    }
    return 1;
}

int kbd_open_wombat_info(crisp_open_wombat_t *out)
{

    if (!out)
        return -1;
    out->present = 0;
    out->protocol = 0;
    out->right_click_mode = CRISP_WOMBAT_RIGHT_CTRL_LEFT;
    out->mouse_scale = 1;
    out->scroll_mode = CRISP_WOMBAT_SCROLL_ARROWS;
    out->host_configured = 0;
    out->pad[0] = out->pad[1] = 0;
    if (!g_ow_present)
        (void)ow_runtime_probe();
    if (!g_ow_present) {
        out->pad[0] = (uint8_t)(-(g_ow_last_err ? g_ow_last_err
                                                : CRISP_WOMBAT_ERR_NOT_PRESENT));
        return 0;
    }
    if (!ow_read_config_retry(2)) {
        (void)ow_reselect_handler();
        (void)ow_read_config_retry(2);
    }
    /* Identity succeeded. Keep present=1 only when status also parsed. */
    if (g_ow_protocol != ADB_OW_PROTOCOL_V2 &&
        g_ow_protocol != ADB_OW_PROTOCOL_V3) {
        g_ow_present = false;
        ow_clear_cache();
        g_ow_last_err = CRISP_WOMBAT_ERR_TRANSFER;
        out->pad[0] = (uint8_t)(-CRISP_WOMBAT_ERR_TRANSFER);
        return 0;
    }
    out->present = 1;
    out->protocol = g_ow_protocol;
    out->right_click_mode = g_ow_right_click;
    out->mouse_scale = g_ow_scale;
    out->scroll_mode = g_ow_scroll;
    out->host_configured = g_ow_host_cfg;
    out->pad[0] = g_ow_fw_ver;
    out->pad[1] = (uint8_t)(-g_ow_last_err);
    return 0;
}

int kbd_open_wombat_apply(const crisp_open_wombat_t *in)
{
    if (!in)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (!g_ow_present)
        (void)ow_runtime_probe();
    if (!g_ow_present)
        return CRISP_WOMBAT_ERR_NOT_PRESENT;
    if (in->mouse_scale < 1 || in->mouse_scale > 16)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (in->right_click_mode > CRISP_WOMBAT_RIGHT_REAL ||
        in->scroll_mode > CRISP_WOMBAT_SCROLL_WHEEL)
        return CRISP_WOMBAT_ERR_TRANSFER;

    (void)ow_read_config_retry(2);
    if (g_ow_protocol == ADB_OW_PROTOCOL_V3) {
        uint8_t cfg[8];
        uint8_t st[8];
        int i, n, tries;
        for (i = 0; i < 8; i++)
            cfg[i] = 0;
        cfg[0] = 0x35;
        cfg[2] = (uint8_t)((in->right_click_mode & 1U) |
                           ((in->scroll_mode & 1U) << 1));
        cfg[3] = in->mouse_scale;
        if (!adb_runtime_begin())
            return CRISP_WOMBAT_ERR_TRANSFER;
        for (tries = 0; tries < 2; tries++) {
            if (adb_paused_listen(3, 2, cfg, 8) != 0)
                continue;
            n = adb_paused_talk(3, 2, st, 8);
            if (ow_parse_v3_status(st, n) &&
                g_ow_right_click == in->right_click_mode &&
                g_ow_scale == in->mouse_scale &&
                g_ow_scroll == in->scroll_mode) {
                adb_runtime_end();
                return 0;
            }
        }
        adb_runtime_end();
        return CRISP_WOMBAT_ERR_TRANSFER;
    }

    {
        uint8_t cfg[2];
        uint8_t r[2];
        uint8_t rc, scale, scroll, host_cfg;
        int n;
        if (g_ow_protocol < ADB_OW_PROTOCOL_V1)
            return CRISP_WOMBAT_ERR_PROTOCOL;
        cfg[0] = (uint8_t)((ADB_OW_BASIC_WRITE_V1 << 4) |
                           (in->right_click_mode & 1U) |
                           ((in->scroll_mode & 1U) << 1) | 4U);
        cfg[1] = in->mouse_scale;
        if (adb_runtime_listen(3, 2, cfg, 2) != 0)
            return CRISP_WOMBAT_ERR_TRANSFER;
        n = adb_runtime_talk(3, 2, r, 2);
        if (!ow_parse_config(r, n, &rc, &scale, &scroll, &host_cfg))
            return CRISP_WOMBAT_ERR_TRANSFER;
        g_ow_right_click = rc;
        g_ow_scale = scale;
        g_ow_scroll = scroll;
        g_ow_host_cfg = host_cfg;
        if (rc != in->right_click_mode ||
            scale != in->mouse_scale ||
            scroll != in->scroll_mode)
            return CRISP_WOMBAT_ERR_TRANSFER;
        return 0;
    }
}

/* ---- open-wombat profile cache (protocol v3) ---- */

static int ow_load_record_paused(int id, uint8_t rec[ADB_OW_RECORD_SIZE])
{
    uint8_t chunk[8];
    uint8_t tmp[42];
    uint8_t seq = 0;
    int got = 0;
    int n;
    int i;
    uint16_t t0;

    if (ow_v3_cmd_paused(8, (uint8_t)id) != 0)
        return CRISP_WOMBAT_ERR_TRANSFER;
    while (got < 42) {
        {
            uint16_t sr = irq_save();
            t0 = via_t1_count();
            n = adb_poll_talk(3, 1, chunk, 8);
            adb_polled_reset_state();
            irq_restore(sr);
        }
        via_delay_us(ADB_OW_CMD_GAP_US);
        via_credit_ticks((uint16_t)(t0 - via_t1_count()));
        if (n != 8 || chunk[0] != seq || ow_crc8(chunk, 7) != chunk[7])
            return CRISP_WOMBAT_ERR_TRANSFER;
        for (i = 0; i < 6 && got < 42; i++)
            tmp[got++] = chunk[1 + i];
        seq++;
    }
    for (i = 0; i < ADB_OW_RECORD_SIZE; i++)
        rec[i] = tmp[i];
    if (!ow_record_checksum_ok(rec))
        return CRISP_WOMBAT_ERR_CHECKSUM;
    return 0;
}

static int ow_ensure_profiles_ready(void)
{
    if (!ow_ensure_ready())
        return g_ow_last_err ? g_ow_last_err : CRISP_WOMBAT_ERR_TRANSFER;
    if (g_ow_fw_ver < 0x09u)
        return CRISP_WOMBAT_ERR_PROTOCOL;
    return 0;
}

static int ow_ensure_record(int id)
{
    uint8_t rec[ADB_OW_RECORD_SIZE];
    int rc;
    int tries;

    rc = ow_ensure_profiles_ready();
    if (rc != 0)
        return rc;
    if (id < 0 || id >= CRISP_GP_BUILTIN_COUNT + g_ow_custom)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (g_ow_rec_valid & (uint16_t)(1u << id))
        return 0;

    if (!adb_runtime_begin()) {
        g_ow_last_err = CRISP_WOMBAT_ERR_TRANSFER;
        return CRISP_WOMBAT_ERR_TRANSFER;
    }
    rc = CRISP_WOMBAT_ERR_TRANSFER;
    for (tries = 0; tries < 5; tries++) {
        rc = ow_load_record_paused(id, rec);
        if (rc == 0)
            break;
        (void)ow_v3_cmd_paused(1, 0);
        via_delay_us(ADB_OW_CMD_GAP_US);
    }
    adb_runtime_end();
    if (rc != 0) {
        g_ow_last_err = rc;
        return rc;
    }
    ow_copy(g_ow_snap + ADB_OW_SNAP_HDR + id * ADB_OW_RECORD_SIZE,
            rec, ADB_OW_RECORD_SIZE);
    g_ow_rec_valid = (uint16_t)(g_ow_rec_valid | (uint16_t)(1u << id));
    g_ow_last_err = 0;
    return 0;
}

static void ow_fill_profile(int id, crisp_gamepad_profile_t *out)
{
    const uint8_t *rec = g_ow_snap + ADB_OW_SNAP_HDR + id * ADB_OW_RECORD_SIZE;
    int i;

    out->id = (uint8_t)id;
    out->builtin = (uint8_t)(id < CRISP_GP_BUILTIN_COUNT ? 1 : 0);
    out->pad[0] = out->pad[1] = 0;
    for (i = 0; i < CRISP_GP_NAME_LEN; i++)
        out->name[i] = (char)rec[i];
    out->name[CRISP_GP_NAME_LEN - 1] = '\0';
    for (i = 0; i < CRISP_GP_CONTROLS; i++)
        out->keys[i] = rec[CRISP_GP_NAME_LEN + i];
    for (i = 0; i < 4; i++)
        out->reserved[i] = rec[CRISP_GP_NAME_LEN + CRISP_GP_CONTROLS + i];
}

int kbd_open_wombat_refresh(void)
{
    g_ow_present = false;
    g_ow_protocol = 0;
    ow_clear_cache();
    g_ow_last_err = CRISP_WOMBAT_ERR_NOT_PRESENT;
    if (!ow_runtime_probe()) {
        (void)adb_runtime_reset_bus();
        if (!ow_runtime_probe())
            return g_ow_last_err ? g_ow_last_err : CRISP_WOMBAT_ERR_NOT_PRESENT;
    }
    if (!ow_ensure_ready())
        return g_ow_last_err ? g_ow_last_err : CRISP_WOMBAT_ERR_TRANSFER;
    return ow_ensure_profiles_ready();
}

int kbd_open_wombat_gamepad_info(crisp_gamepad_info_t *out)
{
    int rc;

    if (!out)
        return CRISP_WOMBAT_ERR_TRANSFER;
    out->present = 0;
    out->protocol = g_ow_protocol;
    out->active = 0;
    out->custom_count = 0;
    out->pad[0] = 0;
    out->pad[1] = 0;
    out->pad[2] = 0;
    out->pad[3] = 0;
    rc = ow_ensure_profiles_ready();
    if (rc != 0) {
        out->pad[0] = (uint8_t)(-rc);
        return rc;
    }
    out->present = 1;
    out->protocol = g_ow_protocol;
    out->active = g_ow_active;
    out->custom_count = g_ow_custom;
    return 0;
}

int kbd_open_wombat_gamepad_read(int id, crisp_gamepad_profile_t *out)
{
    int rc;

    if (!out)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (id < 0 || id >= CRISP_GP_MAX_PROFILES)
        return CRISP_WOMBAT_ERR_TRANSFER;
    rc = ow_ensure_record(id);
    if (rc != 0)
        return rc;
    ow_fill_profile(id, out);
    return 0;
}

int kbd_open_wombat_gamepad_save(int id,
                                 const crisp_gamepad_profile_t *in)
{
    uint8_t rec[ADB_OW_RECORD_SIZE];
    int slot = -1;
    int rc;
    int i;
    int off;

    if (!in)
        return CRISP_WOMBAT_ERR_TRANSFER;
    rc = ow_ensure_profiles_ready();
    if (rc != 0)
        return rc;
    if (id >= 0 && id < CRISP_GP_BUILTIN_COUNT) {
        if (g_ow_fw_ver < 0x08u)
            return CRISP_WOMBAT_ERR_PROTOCOL;
        slot = id;
    } else if (id < 0 || id >= CRISP_GP_BUILTIN_COUNT + g_ow_custom) {
        if (g_ow_custom >= CRISP_GP_MAX_CUSTOM)
            return CRISP_WOMBAT_ERR_TRANSFER;
        slot = g_ow_custom;
    } else {
        slot = id - CRISP_GP_BUILTIN_COUNT;
    }

    for (i = 0; i < ADB_OW_RECORD_SIZE; i++)
        rec[i] = 0;
    for (i = 0; i < CRISP_GP_NAME_LEN - 1 && in->name[i]; i++)
        rec[i] = (uint8_t)in->name[i];
    rec[CRISP_GP_NAME_LEN - 1] = 0;
    for (i = 0; i < CRISP_GP_CONTROLS; i++) {
        uint8_t k = in->keys[i];
        if (k >= 0x80u && k != CRISP_GP_KEY_NONE)
            k = CRISP_GP_KEY_NONE;
        rec[CRISP_GP_NAME_LEN + i] = k;
    }
    {
        uint32_t sum = gp_record_checksum(rec);
        rec[36] = (uint8_t)(sum & 0xFF);
        rec[37] = (uint8_t)((sum >> 8) & 0xFF);
        rec[38] = (uint8_t)((sum >> 16) & 0xFF);
        rec[39] = (uint8_t)((sum >> 24) & 0xFF);
    }

    if (!adb_runtime_begin())
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (id >= 0 && id < CRISP_GP_BUILTIN_COUNT)
        rc = ow_v3_cmd_paused(7, (uint8_t)id);
    else
        rc = ow_v3_cmd_paused(3, (uint8_t)slot);
    off = 0;
    while (rc == 0 && off < ADB_OW_RECORD_SIZE) {
        uint8_t pkt[8];
        int n = ADB_OW_RECORD_SIZE - off;
        if (n > 6)
            n = 6;
        for (i = 0; i < 8; i++)
            pkt[i] = 0;
        pkt[0] = 0x36;
        ow_copy(pkt + 2, rec + off, n);
        rc = adb_paused_listen(3, 2, pkt, 8);
        off += n;
    }
    adb_runtime_end();
    if (rc != 0)
        return CRISP_WOMBAT_ERR_TRANSFER;
    {
        int rec_id = (id >= 0 && id < CRISP_GP_BUILTIN_COUNT) ?
                     id : (CRISP_GP_BUILTIN_COUNT + slot);
        uint8_t rb[ADB_OW_RECORD_SIZE];
        g_ow_rec_valid = (uint16_t)(g_ow_rec_valid &
                                    (uint16_t)~(1u << rec_id));
        if (!adb_runtime_begin())
            return CRISP_WOMBAT_ERR_TRANSFER;
        rc = ow_load_record_paused(rec_id, rb);
        adb_runtime_end();
        if (rc != 0)
            return rc;
        for (i = 0; i < 36; i++) {
            if (rb[i] != rec[i])
                return CRISP_WOMBAT_ERR_TRANSFER;
        }
        ow_copy(g_ow_snap + ADB_OW_SNAP_HDR + rec_id * ADB_OW_RECORD_SIZE,
                rb, ADB_OW_RECORD_SIZE);
        g_ow_rec_valid = (uint16_t)(g_ow_rec_valid | (uint16_t)(1u << rec_id));
        (void)ow_read_config_retry(2);
        return rec_id;
    }
}

int kbd_open_wombat_gamepad_set_active(int id)
{
    int rc;

    if (id < 0 || id >= CRISP_GP_MAX_PROFILES)
        return CRISP_WOMBAT_ERR_TRANSFER;
    rc = ow_ensure_profiles_ready();
    if (rc != 0)
        return rc;
    if (id >= CRISP_GP_BUILTIN_COUNT + g_ow_custom)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (!adb_runtime_begin())
        return CRISP_WOMBAT_ERR_TRANSFER;
    rc = ow_v3_cmd_paused(4, (uint8_t)id);
    adb_runtime_end();
    if (rc != 0)
        return CRISP_WOMBAT_ERR_TRANSFER;
    if (!ow_read_config_retry(2))
        return CRISP_WOMBAT_ERR_TRANSFER;
    return g_ow_active == (uint8_t)id ? 0 : CRISP_WOMBAT_ERR_TRANSFER;
}

void kbd_init(bool use_adb)
{
    g_use_adb = use_adb;
    g_head = 0;
    g_tail = 0;
    g_shift = false;
    g_caps = false;
    g_ctrl = false;
    g_cmd = false;
    g_opt = false;
    g_gui_head = 0;
    g_gui_tail = 0;

    if (use_adb) {
        VIA_DDRB = (VIA_DDRB | ADB_ST_MASK) & ~ADB_CTLR_IRQ;
        VIA_ORB |= ADB_ST_IDLE;
        VIA_ACR = (VIA_ACR & ~ACR_SR_MASK) | ACR_SR_IN_EXT;
        (void)VIA_SR;
        VIA_IFR = VIA_INT_SR;
        VIA_IER = VIA_IER_SET | VIA_INT_SR;
        adb_try_extended_mouse();
        adb_state = ADB_IDLE;
        adb_last_cmd = 0;
        adb_last_talk = ADB_TALK0(2);
        adb_poll_cmd = ADB_TALK0(2);
        adb_last_tick = via_get_ticks();
        adb_start(ADB_TALK0(2));
    } else {
        VIA_IFR = VIA_INT_SR | VIA_INT_T2;
        VIA_IER = VIA_IER_SET | VIA_INT_SR;
        pk_keypad = false;
        pk_send(KBD_MODEL);
    }
}

void kbd_late_probe(void)
{
    if (!g_use_adb || g_ow_present)
        return;
    if (!adb_runtime_begin())
        return;
    adb_try_extended_mouse();
    adb_runtime_end();
}

void kbd_via_sr_irq(void)
{
    if (g_use_adb)
        adb_sr_irq();
    else
        pk_sr_irq();
}

void kbd_via_t2_irq(void)
{
    if (!g_use_adb)
        pk_t2_irq();
}

void kbd_poll_tick(void)
{
    if (g_use_adb)
        adb_poll_tick();

    if (g_rep_active) {
        uint32_t now = via_get_ticks();
        if ((int32_t)(now - g_rep_next_tick) >= 0) {
            emit_mac_key(g_rep_keycode);
            g_rep_next_tick = now + KBD_REP_RATE;
        }
    }
    /* Backup wake: if a key or queued GUI event is waiting, do not leave
     * a sleeping app idle until the timeout. */
    if (ui_gui_active())
        ui_wake_ready_waiters();

    /* Foreground jobs may not be reading the keyboard; still catch serial Ctrl-C. */
    if (proc_has_foreground() && !tty_is_raw()) {
        int c = scc_getc_poll();
        if (c == 0x03)
            proc_request_sigint();
        else if (c >= 0)
            ring_push((char)c);
    }
}

int kbd_getc_nonblock(void)
{
    int c = -1;
    if (g_head != g_tail) {
        c = (int)(uint8_t)g_ring[g_tail];
        g_tail = (g_tail + 1U) & (KBD_RING_SIZE - 1U);
    } else {
        c = scc_getc_poll();
    }
    /* Serial Ctrl-C does not pass through the ADB key emitter. */
    if (c == 0x03 && proc_has_foreground() && !tty_is_raw()) {
        proc_request_sigint();
        return -1;
    }
    return c;
}

char kbd_getc(void)
{
    for (;;) {
        int c = kbd_getc_nonblock();
        if (c >= 0)
            return (char)c;
        net_timer();
        floppy_idle();
        cpu_halt();
    }
}

int kbd_gui_poll(uint16_t *key, uint16_t *mods, int *up)
{
    if (g_gui_head == g_gui_tail)
        return 0;
    if (key)
        *key = g_guiq[g_gui_tail].key;
    if (mods)
        *mods = g_guiq[g_gui_tail].mods;
    if (up)
        *up = g_guiq[g_gui_tail].up;
    g_gui_tail = (uint8_t)((g_gui_tail + 1U) % KBD_GUI_QDEPTH);
    return 1;
}

void kbd_gui_flush(void)
{
    uint16_t sr = irq_save();
    g_gui_tail = g_gui_head;
    irq_restore(sr);
}
