#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    FACE_NONE, FACE_IDLE, FACE_WAKE, FACE_LISTEN, FACE_THINK, FACE_SPEAK,
    FACE_BUSY, FACE_SUCCESS, FACE_ERROR, FACE_BORED, FACE_SLEEP, FACE_HAPPY,
    FACE_SORRY, FACE_NOTIFY, FACE_CONFIRM, FACE_FOLLOWUP, FACE_BLINK,
    FACE_BIRTHDAY, FACE_NEWYEAR, FACE_PRAISE, FACE_LONGTIME, FACE_COUNT
} face_t;

void face_init(void);
void face_set(face_t state);
void face_once(face_t event);
void face_reset(void);
face_t face_reply(const char *id);
bool face_loops(face_t face);
bool face_reserved_file(const char *name);
void face_media(bool mounted);        /* Display lock held */
FILE *face_frame(bool camera, uint32_t *duration); /* Display lock held */
void face_read_error(void);          /* Display lock held */
