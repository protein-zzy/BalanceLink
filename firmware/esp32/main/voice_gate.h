#pragma once
#include <stdbool.h>
#include <stdint.h>

#define VOICE_RATE 16000U
#define VOICE_QUIET_FRAMES (VOICE_RATE * 2U)

typedef struct {
    unsigned floor;
    unsigned calibration_frames;
    unsigned speech_frames;
    unsigned quiet_frames;
    bool speaking;
} voice_gate_t;

static inline bool voice_gate_feed(voice_gate_t *gate, unsigned level, unsigned frames) {
    if (!gate->calibration_frames) gate->floor = level;
    if (gate->calibration_frames < VOICE_RATE / 4) {
        gate->calibration_frames += frames;
        if (level < gate->floor) gate->floor = level;
        return false;
    }
    unsigned margin = gate->floor / 2 + 18;
    if (!gate->speaking) {
        if (level > gate->floor + margin * 2) {
            gate->speech_frames += frames;
            if (gate->speech_frames >= VOICE_RATE / 16) gate->speaking = true;
        } else {
            gate->speech_frames = 0;
            if (level <= gate->floor + margin)
                gate->floor = (gate->floor * 7 + level) / 8;
        }
    } else if (level <= gate->floor + margin) {
        gate->quiet_frames += frames;
    } else {
        gate->quiet_frames = 0;
    }
    return gate->speaking && gate->quiet_frames >= VOICE_QUIET_FRAMES;
}
