/*
 * the crisp kernel — Mac Plus/SE PWM sound
 *
 * Hardware plays 370 words per frame from a fixed buffer at MemTop-$0300.
 * Each word's high (even) byte is the sample; the low byte is floppy PWM
 * and must not be written. 0x80 is silence. The buffer is refilled each VBL.
 */
#include "gui.h"
#include "crisp.h"
#include "kalloc.h"
#include "kstring.h"

#define SND_WORDS     370
#define SND_PCM_MAX   4096
#define SOUND_BASE    0x0266UL
#define MEMTOP_ADDR   0x0108UL
#define SND_MAIN_OFF  0x0300UL

static volatile uint8_t *g_hw;
static uint8_t *g_pcm;
static uint16_t g_pcm_len;
static uint16_t g_pcm_pos;
static uint16_t g_beep_left;
static uint8_t  g_phase;
static int      g_ready;

static uint32_t snd_memtop(void)
{
    const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;
    uint32_t memtop = MMIO32(MEMTOP_ADDR);

    if (bi->magic == BOOT_INFO_MAGIC && bi->memtop >= MIN_MEMTOP)
        return bi->memtop;
    if (memtop >= MIN_MEMTOP && (memtop & 0x3FFUL) == 0)
        return memtop;
    return MIN_MEMTOP;
}

static void snd_put(int i, uint8_t sample)
{
    g_hw[(uint32_t)i * 2U] = sample;
}

static void snd_silence(void)
{
    int i;
    for (i = 0; i < SND_WORDS; i++)
        snd_put(i, 0x80);
}

static void snd_hw_setup(void)
{
    VIA_DDRA = (uint8_t)(VIA_DDRA | 0x0FU);
    VIA_DDRB = (uint8_t)(VIA_DDRB | 0x80U);
    VIA_ORA = (uint8_t)((VIA_ORA & (uint8_t)~0x0FU) | 0x08U | 0x07U);
    MMIO32(SOUND_BASE) = (uint32_t)(uintptr_t)g_hw;
}

static void snd_enable(int on)
{
    snd_hw_setup();
    if (on)
        VIA_ORB = (uint8_t)(VIA_ORB & (uint8_t)~0x80U); /* 0 = sound enabled */
    else
        VIA_ORB = (uint8_t)(VIA_ORB | 0x80U);
}

void snd_init(void)
{
    g_hw = (volatile uint8_t *)(uintptr_t)(snd_memtop() - SND_MAIN_OFF);
    g_pcm_len = 0;
    g_pcm_pos = 0;
    g_beep_left = 0;
    g_phase = 0;
    snd_silence();
    snd_enable(0);
    g_ready = 1;
}

void snd_beep(void)
{
    if (!g_ready)
        snd_init();
    g_beep_left = 8; /* ~8 frames ≈ 130 ms */
    g_pcm_len = 0;
    snd_enable(1);
}

int snd_play(const uint8_t *pcm, uint16_t len)
{
    if (!pcm || len == 0)
        return -1;
    if (!g_ready)
        snd_init();
    if (!g_pcm) {
        g_pcm = (uint8_t *)kmalloc(SND_PCM_MAX);
        if (!g_pcm)
            return -1;
    }
    if (len > SND_PCM_MAX)
        len = SND_PCM_MAX;
    kmemcpy(g_pcm, pcm, len);
    g_pcm_len = len;
    g_pcm_pos = 0;
    g_beep_left = 0;
    snd_enable(1);
    return (int)len;
}

int snd_write(const void *buf, uint32_t len)
{
    if (!buf || len == 0)
        return 0;
    if (len > SND_PCM_MAX)
        len = SND_PCM_MAX;
    return snd_play((const uint8_t *)buf, (uint16_t)len);
}

void snd_vbl(void)
{
    int i;
    if (!g_ready)
        return;
    if (g_beep_left) {
        for (i = 0; i < SND_WORDS; i++) {
            snd_put(i, (g_phase & 8) ? 0xC0 : 0x40);
            g_phase++;
        }
        g_beep_left--;
        if (!g_beep_left) {
            snd_silence();
            snd_enable(0);
        }
        return;
    }
    if (g_pcm && g_pcm_pos < g_pcm_len) {
        for (i = 0; i < SND_WORDS; i++) {
            if (g_pcm_pos < g_pcm_len)
                snd_put(i, g_pcm[g_pcm_pos++]);
            else
                snd_put(i, 0x80);
        }
        if (g_pcm_pos >= g_pcm_len) {
            g_pcm_len = 0;
            snd_silence();
            snd_enable(0);
        }
    }
}
