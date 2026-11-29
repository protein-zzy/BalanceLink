#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void wake_word_start(void);
void wake_word_feed(const int32_t *stereo, size_t frames);
void wake_word_playing(bool playing);
