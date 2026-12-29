/* ToneMute v0.5 - find and silence a stuck sound.
 * Hold L + R on the GamePad, then press:
 *   D-pad Right: mute the next playing voice (one at a time)
 *   D-pad Up   : mute this sound and SAVE it
 *   D-pad Left : go back to the previous voice
 *   D-pad Down : unmute and forget saved sounds
 */
#include <sndcore2/voice.h>
#include <stdio.h>
#include <vpad/input.h>
#include <wups.h>

WUPS_PLUGIN_NAME("ToneMute");
WUPS_PLUGIN_DESCRIPTION("Finds and mutes a stuck sound");
WUPS_PLUGIN_VERSION("0.5");
WUPS_PLUGIN_AUTHOR("homebrew");
WUPS_PLUGIN_LICENSE("GPL");
WUPS_USE_STORAGE("tonemute");

#define MAX_VOICES 96
#define MAX_SAVED 16

static AXVoice *voices[MAX_VOICES];
static AXVoiceVeData lastVe[MAX_VOICES];
static int haveVe[MAX_VOICES];
static int selected = -1;
static uint32_t print_[MAX_VOICES]; /* fingerprint of each voice's sound */
static uint32_t saved[MAX_SAVED];
static uint32_t savedCount = 0;

static int isSaved(uint32_t print) {
    for (uint32_t i = 0; print && i < savedCount; i++) {
        if (saved[i] == print) return 1;
    }
    return 0;
}

/* Hash the start of the sample data, plus its format and length */
static uint32_t fingerprint(const AXVoiceOffsets *o) {
    if (!o || !o->data) return 0;
    uint32_t bytes = o->endOffset;
    if (o->dataType == AX_VOICE_FORMAT_ADPCM) bytes /= 2;
    if (o->dataType == AX_VOICE_FORMAT_LPCM16) bytes *= 2;
    if (bytes > 256) bytes = 256;

    uint32_t hash = 2166136261u;
    hash          = (hash ^ o->dataType) * 16777619u;
    hash          = (hash ^ o->endOffset) * 16777619u;
    const uint8_t *data = (const uint8_t *) o->data;
    for (uint32_t i = 0; i < bytes; i++) {
        hash = (hash ^ data[i]) * 16777619u;
    }
    return hash ? hash : 1;
}

static void loadSaved(void) {
    savedCount     = 0;
    uint32_t count = 0;
    if (WUPSStorageAPI_GetU32(NULL, "count", &count) != WUPS_STORAGE_ERROR_SUCCESS) return;
    for (uint32_t i = 0; i < count && i < MAX_SAVED; i++) {
        char key[8];
        snprintf(key, sizeof(key), "s%u", (unsigned) i);
        if (WUPSStorageAPI_GetU32(NULL, key, &saved[savedCount]) == WUPS_STORAGE_ERROR_SUCCESS) {
            savedCount++;
        }
    }
}

static void writeSaved(void) {
    WUPSStorageAPI_StoreU32(NULL, "count", savedCount);
    for (uint32_t i = 0; i < savedCount; i++) {
        char key[8];
        snprintf(key, sizeof(key), "s%u", (unsigned) i);
        WUPSStorageAPI_StoreU32(NULL, key, saved[i]);
    }
    WUPSStorageAPI_SaveStorage(false);
}

static int isMuted(uint32_t i) {
    return isSaved(print_[i]) || (int) i == selected;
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

/* The game is giving a voice a new sound: identify it */
DECL_FUNCTION(void, AXSetVoiceOffsets, AXVoice *v, AXVoiceOffsets *offsets) {
    real_AXSetVoiceOffsets(v, offsets);
    if (v && v->index < MAX_VOICES) {
        int i          = v->index;
        int was        = isMuted(i);
        voices[i]      = v;
        print_[i]      = fingerprint(offsets);
        if (haveVe[i] && was != isMuted(i)) {
            AXVoiceVeData ve = lastVe[i];
            if (isMuted(i)) {
                ve.volume = 0;
                ve.delta  = 0;
            }
            real_AXSetVoiceVe(v, &ve);
        }
    }
}

/* Forget a voice once the game gives it back */
DECL_FUNCTION(void, AXFreeVoice, AXVoice *v) {
    if (v && v->index < MAX_VOICES) {
        voices[v->index] = NULL;
        haveVe[v->index] = 0;
        print_[v->index] = 0;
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

/* Ask the system what a voice is playing, rather than relying on having seen it being set */
static void identify(int i) {
    if (!voices[i]) return;
    AXVoiceOffsets o = {0};
    AXGetVoiceOffsets(voices[i], &o);
    print_[i] = fingerprint(&o);
}

/* Look for saved sounds among the playing voices */
static void scanVoices(void) {
    if (!savedCount) return;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!voices[i] || voices[i]->state != AX_VOICE_STATE_PLAYING) continue;
        identify(i);
        /* Only touch matching voices, so other game audio is left alone */
        if (isMuted(i)) {
            AXVoiceVeData silent = {0, 0};
            AXVoiceBegin(voices[i]);
            real_AXSetVoiceVe(voices[i], &silent);
            AXVoiceEnd(voices[i]);
        }
    }
}

/* dir is +1 for the next voice, -1 for the previous one */
static void selectStep(int dir) {
    for (int step = 1; step <= MAX_VOICES; step++) {
        int from = selected < 0 ? (dir > 0 ? -1 : 0) : selected;
        int i    = (from + dir * step + 2 * MAX_VOICES) % MAX_VOICES;
        if (voices[i] && !isSaved(print_[i]) && voices[i]->state == AX_VOICE_STATE_PLAYING) {
            selected = i;
            return;
        }
    }
    selected = -1;
}

DECL_FUNCTION(int32_t, VPADRead, VPADChan chan, VPADStatus *buf, uint32_t count, VPADReadError *err) {
    int32_t result = real_VPADRead(chan, buf, count, err);
    static uint32_t ticks = 0;
    if (result > 0 && ++ticks % 30 == 0) scanVoices();
    if (result > 0 && buf && (buf[0].hold & VPAD_BUTTON_L) && (buf[0].hold & VPAD_BUTTON_R)) {
        uint32_t pressed = buf[0].trigger;
        if (pressed & VPAD_BUTTON_RIGHT) {
            selectStep(1);
            applyMutes();
        } else if (pressed & VPAD_BUTTON_LEFT) {
            selectStep(-1);
            applyMutes();
        } else if (pressed & VPAD_BUTTON_UP) {
            if (selected >= 0) identify(selected);
            if (selected >= 0 && print_[selected] && !isSaved(print_[selected]) && savedCount < MAX_SAVED) {
                saved[savedCount++] = print_[selected];
                writeSaved();
                applyMutes();
            }
        } else if (pressed & VPAD_BUTTON_DOWN) {
            selected   = -1;
            savedCount = 0;
            writeSaved();
            applyMutes();
        }
    }
    return result;
}

ON_APPLICATION_START() {
    for (int i = 0; i < MAX_VOICES; i++) {
        voices[i] = NULL;
        haveVe[i] = 0;
        print_[i] = 0;
    }
    selected = -1;
    loadSaved();
}

WUPS_MUST_REPLACE(AXSetVoiceVe, WUPS_LOADER_LIBRARY_SNDCORE2, AXSetVoiceVe);
WUPS_MUST_REPLACE(AXSetVoiceState, WUPS_LOADER_LIBRARY_SNDCORE2, AXSetVoiceState);
WUPS_MUST_REPLACE(AXSetVoiceOffsets, WUPS_LOADER_LIBRARY_SNDCORE2, AXSetVoiceOffsets);
WUPS_MUST_REPLACE(AXFreeVoice, WUPS_LOADER_LIBRARY_SNDCORE2, AXFreeVoice);
WUPS_MUST_REPLACE(VPADRead, WUPS_LOADER_LIBRARY_VPAD, VPADRead);
