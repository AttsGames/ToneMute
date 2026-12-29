/* ToneMute v0.2 - find and silence a stuck sound.
 * Hold L + R on the GamePad, then press:
 *   D-pad Right: mute the next playing voice (one at a time)
 *   D-pad Up   : keep the current voice muted
 *   D-pad Down : mute ALL voices (test)
 *   D-pad Left : unmute everything
 */
#include <sndcore2/voice.h>
#include <vpad/input.h>
#include <wups.h>

WUPS_PLUGIN_NAME("ToneMute");
WUPS_PLUGIN_DESCRIPTION("Finds and mutes a stuck sound");
WUPS_PLUGIN_VERSION("0.2");
WUPS_PLUGIN_AUTHOR("homebrew");
WUPS_PLUGIN_LICENSE("GPL");

#define MAX_VOICES 96

static AXVoice *voices[MAX_VOICES];
static AXVoiceVeData lastVe[MAX_VOICES];
static int haveVe[MAX_VOICES];
static int selected = -1;
static int kept[MAX_VOICES];
static int muteAll = 0;

static int isMuted(uint32_t i) {
    return muteAll || kept[i] || (int) i == selected;
}

DECL_FUNCTION(void, AXSetVoiceVe, AXVoice *v, AXVoiceVeData *ve) {
    if (v && ve && v->index < MAX_VOICES) {
        voices[v->index] = v;
        lastVe[v->index] = *ve;
        haveVe[v->index] = 1;
        if (isMuted(v->index)) {
            AXVoiceVeData silent = {0, 0};
            real_AXSetVoiceVe(v, &silent);
            return;
        }
    }
    real_AXSetVoiceVe(v, ve);
}

DECL_FUNCTION(void, AXSetVoiceState, AXVoice *v, AXVoiceState state) {
    if (v && v->index < MAX_VOICES) {
        voices[v->index] = v;
        if (state == AX_VOICE_STATE_PLAYING && isMuted(v->index)) {
            AXVoiceVeData silent = {0, 0};
            real_AXSetVoiceVe(v, &silent);
        }
    }
    real_AXSetVoiceState(v, state);
}

/* Forget a voice once the game gives it back */
DECL_FUNCTION(void, AXFreeVoice, AXVoice *v) {
    if (v && v->index < MAX_VOICES) {
        voices[v->index] = NULL;
        haveVe[v->index] = 0;
    }
    real_AXFreeVoice(v);
}

/* Push the current mute choice to every known voice */
static void applyMutes(void) {
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!voices[i] || !haveVe[i]) continue;
        AXVoiceVeData ve = lastVe[i];
        if (isMuted(i)) {
            ve.volume = 0;
            ve.delta  = 0;
        }
        AXVoiceBegin(voices[i]);
        real_AXSetVoiceVe(voices[i], &ve);
        AXVoiceEnd(voices[i]);
    }
}

static void selectNext(void) {
    for (int step = 1; step <= MAX_VOICES; step++) {
        int i = (selected + step) % MAX_VOICES;
        if (voices[i] && !kept[i] && voices[i]->state == AX_VOICE_STATE_PLAYING) {
            selected = i;
            return;
        }
    }
    selected = -1;
}

DECL_FUNCTION(int32_t, VPADRead, VPADChan chan, VPADStatus *buf, uint32_t count, VPADReadError *err) {
    int32_t result = real_VPADRead(chan, buf, count, err);
    if (result > 0 && buf && (buf[0].hold & VPAD_BUTTON_L) && (buf[0].hold & VPAD_BUTTON_R)) {
        uint32_t pressed = buf[0].trigger;
        if (pressed & VPAD_BUTTON_RIGHT) {
            muteAll = 0;
            selectNext();
            applyMutes();
        } else if (pressed & VPAD_BUTTON_UP) {
            if (selected >= 0) kept[selected] = 1;
        } else if (pressed & VPAD_BUTTON_DOWN) {
            muteAll = 1;
            applyMutes();
        } else if (pressed & VPAD_BUTTON_LEFT) {
            muteAll  = 0;
            selected = -1;
            for (int i = 0; i < MAX_VOICES; i++) kept[i] = 0;
            applyMutes();
        }
    }
    return result;
}

ON_APPLICATION_START() {
    for (int i = 0; i < MAX_VOICES; i++) {
        voices[i] = NULL;
        haveVe[i] = 0;
        kept[i]   = 0;
    }
    selected = -1;
    muteAll  = 0;
}

WUPS_MUST_REPLACE(AXSetVoiceVe, WUPS_LOADER_LIBRARY_SNDCORE2, AXSetVoiceVe);
WUPS_MUST_REPLACE(AXSetVoiceState, WUPS_LOADER_LIBRARY_SNDCORE2, AXSetVoiceState);
WUPS_MUST_REPLACE(AXFreeVoice, WUPS_LOADER_LIBRARY_SNDCORE2, AXFreeVoice);
WUPS_MUST_REPLACE(VPADRead, WUPS_LOADER_LIBRARY_VPAD, VPADRead);
