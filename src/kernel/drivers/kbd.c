/*
 * the crisp kernel — Macintosh keyboard driver (ADB on SE/Classic + VIA on Plus)
 *
 * Translates Mac keycodes directly into ASCII in a 64-byte ring buffer.
 * Also accepts polled SCC Channel A serial input in kbd_getc().
 */
#include "crisp.h"
#include "proc.h"
#include "netif.h"
#include "gui.h"

#define KBD_RING_SIZE 64

static volatile char     g_ring[KBD_RING_SIZE];
static volatile uint8_t  g_head;
static volatile uint8_t  g_tail;
static bool              g_use_adb;

/* Modifier & key-repeat state */
static bool     g_shift;
static bool     g_caps;
static bool     g_ctrl;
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

static void emit_mac_key(uint8_t keycode)
{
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

    if (g_ctrl) {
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

    /* Modifiers: Shift (0x38 / 0x7B), CapsLock (0x39), Ctrl (0x36 / 0x7D), Cmd (0x37) */
    if (keycode == 0x38 || keycode == 0x7B) {
        g_shift = !key_up;
        return;
    }
    if (keycode == 0x39) {
        if (!key_up)
            g_caps = !g_caps;
        return;
    }
    if (keycode == 0x36 || keycode == 0x7D || keycode == 0x37) {
        g_ctrl = !key_up;
        return;
    }

    if (key_up) {
        if (g_rep_active && g_rep_keycode == keycode)
            g_rep_active = false;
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
#define ADB_TALK0(a)    (((a) << 4) | 0x0C)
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
        uint8_t pkt[2];
        pkt[0] = adb_reply[1];
        pkt[1] = adb_reply[2];
        mouse_adb_report(pkt, 2);
    }
}

static void adb_sr_irq(void)
{
    uint8_t status = VIA_ORB & (ADB_ST_MASK | ADB_CTLR_IRQ);
    uint8_t x;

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

    /* Do not interrupt active hardware autopoll; only kick if bus is quiet (~50 ms) */
    if (idle_ticks < 3)
        return;
    if ((VIA_IFR & VIA_INT_SR) || !(VIA_ORB & ADB_CTLR_IRQ))
        return;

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
void kbd_init(bool use_adb)
{
    g_use_adb = use_adb;
    g_head = 0;
    g_tail = 0;
    g_shift = false;
    g_caps = false;
    g_ctrl = false;

    if (use_adb) {
        VIA_DDRB = (VIA_DDRB | ADB_ST_MASK) & ~ADB_CTLR_IRQ;
        VIA_ORB |= ADB_ST_IDLE;
        VIA_ACR = (VIA_ACR & ~ACR_SR_MASK) | ACR_SR_IN_EXT;
        (void)VIA_SR;
        VIA_IFR = VIA_INT_SR;
        VIA_IER = VIA_IER_SET | VIA_INT_SR;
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
        cpu_halt();
    }
}
