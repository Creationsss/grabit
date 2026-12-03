// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_OCR_WORDS_INTERNAL_H
#define GRABIT_OCR_WORDS_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ocr/ocr.h"

size_t grabit_ocr_alnum_count(const char *s);
bool grabit_ocr_same_line(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b);
bool grabit_ocr_beside(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b);

static inline int32_t grabit_ocr_h_gap(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	return a->x > b->x + b->w ? a->x - (b->x + b->w) : b->x - (a->x + a->w);
}

static inline int32_t grabit_ocr_v_shared(const struct grabit_ocr_word *a,
										  const struct grabit_ocr_word *b) {
	int32_t top = a->y > b->y ? a->y : b->y;
	int32_t bot = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
	return bot - top;
}

static inline bool grabit_ocr_same_row(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	int32_t mh = a->h < b->h ? a->h : b->h;
	return grabit_ocr_v_shared(a, b) >= mh / 2;
}

#endif
