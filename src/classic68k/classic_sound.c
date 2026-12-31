/* classic_sound.c - Sound Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Sound Manager traps using host audio via AudioToolbox.
 * Channel table is fixed-size; channels are referenced by index
 * (returned as a synthetic pointer to the caller).
 *
 * Sound generation is minimal: noteCmd/freqCmd play the system alert
 * sound via AudioServicesPlaySystemSound.  This is sufficient for
 * apps that use the Sound Manager for alerts and simple beeps without
 * requiring a full audio engine.
 *
 * All guest accesses go through ppcx's big-endian accessors.
 */

#include "classic_sound.h"

#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, mem_mapped */
#include "lowmem.h" /* LM_MemErr */

#include <stdio.h>
#include <string.h>
#include <AudioToolbox/AudioServices.h>

/* Channel table. */
static struct classic_sound_channel g_channels[CLASSIC_SOUND_MAX_CHANNELS];
static int g_sound_inited = 0;

static void sound_ensure_inited(void) {
    if (g_sound_inited) return;
    memset(g_channels, 0, sizeof(g_channels));
    g_sound_inited = 1;
}

int classic_sound_new_channel(uint16_t synth, uint32_t init) {
    sound_ensure_inited();
    for (int i = 0; i < CLASSIC_SOUND_MAX_CHANNELS; i++) {
        if (!g_channels[i].in_use) {
            g_channels[i].in_use = 1;
            g_channels[i].synth = synth;
            g_channels[i].init = init;
            g_channels[i].volume = 255;   /* default max volume */
            g_channels[i].last_cmd = 0;
            g_channels[i].last_param1 = 0;
            g_channels[i].last_param2 = 0;
            return i;
        }
    }
    return -1;   /* no free channels */
}

void classic_sound_dispose_channel(int channel) {
    if (channel < 0 || channel >= CLASSIC_SOUND_MAX_CHANNELS) return;
    g_channels[channel].in_use = 0;
    g_channels[channel].synth = 0;
    g_channels[channel].init = 0;
    g_channels[channel].volume = 0;
    g_channels[channel].last_cmd = 0;
    g_channels[channel].last_param1 = 0;
    g_channels[channel].last_param2 = 0;
}

int classic_sound_do_command(int channel, uint16_t cmd,
                             int16_t param1, int16_t param2) {
    if (channel < 0 || channel >= CLASSIC_SOUND_MAX_CHANNELS) return -50; /* paramErr */
    if (!g_channels[channel].in_use) return -50;

    g_channels[channel].last_cmd = cmd;
    g_channels[channel].last_param1 = param1;
    g_channels[channel].last_param2 = param2;

    /* Execute note/freq commands immediately for audible feedback. */
    switch (cmd) {
    case kNoteCmd:
        /* param1: high byte = amplitude, low byte = note (MIDI) */
        /* param2: duration in half-milliseconds */
        classic_sound_beep(0, param2);
        break;
    case kFreqCmd:
        /* param1: frequency in Hz (16.8 fixed point) */
        /* param2: duration in half-milliseconds */
        classic_sound_beep(param1 >> 8, param2);
        break;
    case kAmpCmd:
        /* param1: amplitude (0-255) */
        g_channels[channel].volume = param1;
        break;
    case kQuietCmd:
        /* silence */
        break;
    case kFlushCmd:
        /* clear queue */
        break;
    default:
        /* accept other commands without action */
        break;
    }
    return 0;   /* noErr */
}

int classic_sound_do_immediate(int channel, uint16_t cmd,
                               int16_t param1, int16_t param2) {
    if (channel < 0 || channel >= CLASSIC_SOUND_MAX_CHANNELS) return -50;
    if (!g_channels[channel].in_use) return -50;
    return classic_sound_do_command(channel, cmd, param1, param2);
}

int classic_sound_play(uint32_t snd_handle, int async) {
    (void)snd_handle;
    (void)async;
    /* Stub: accept the play request without actual sound data parsing. */
    return 0;   /* noErr */
}

uint16_t classic_sound_version(void) {
    return CLASSIC_SOUND_VERSION;
}

int classic_sound_beep(uint16_t frequency, uint16_t duration_ms) {
    /* Play the system alert sound.  Frequency/duration are ignored for
       now; AudioServicesPlaySystemSound plays the default alert. */
    (void)frequency;
    (void)duration_ms;
    AudioServicesPlaySystemSound(1000);   /* system alert sound */
    return 0;
}
