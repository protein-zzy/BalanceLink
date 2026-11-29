#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void assistant_start(bool setup);
void assistant_trigger(void);
void assistant_toggle_dialogue(void);
bool assistant_audio_valid(void);
void assistant_audio_finished(bool completed);
bool assistant_busy(void);
void assistant_mic(const int32_t *stereo, size_t frames);
bool assistant_audio_take(int16_t **pcm, size_t *samples);
bool camera_snapshot(uint8_t *jpeg, size_t capacity, size_t *size);
