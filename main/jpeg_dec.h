#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Decode a baseline JPEG to RGB565 in PSRAM, auto-scaled (1/1..1/8) so the
 * result fits max_w x max_h. Caller frees the returned buffer. NULL on
 * failure (progressive JPEGs are not supported by tjpgd). */
uint16_t *jpeg_decode_rgb565(const uint8_t *data, size_t len,
                             int max_w, int max_h, int *out_w, int *out_h);

/* A JPEG file, read a little at a time so the whole file is never in RAM:
 * its size in pixels, false when this decoder cannot read the picture. */
bool jpeg_size_file(FILE *f, int *w, int *h);

/* Decode a JPEG file to exactly tw x th RGB565 into out (tw * th * 2 bytes),
 * smoothly scaled as it comes in: the picture at its own size never exists. */
bool jpeg_decode_file(FILE *f, int tw, int th, uint16_t *out);
