// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_OCR_WORDS_INTERNAL_H
#define GRABIT_OCR_WORDS_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ocr/ocr.h"
#include "util/rect.h"

size_t grabit_ocr_alnum_count(const char *s);
int grabit_ocr_words_push(struct grabit_ocr_words *out, size_t *cap, const struct grabit_ocr_word *w);
bool grabit_ocr_same_line(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b);
bool grabit_ocr_beside(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b);

static inline struct rect grabit_ocr_word_rect(const struct grabit_ocr_word *w) {
	return (struct rect){w->x, w->y, w->w, w->h};
}

static inline int32_t grabit_ocr_h_gap(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	return a->x > b->x + b->w ? a->x - (b->x + b->w) : b->x - (a->x + a->w);
}

static inline bool grabit_ocr_same_row(const struct grabit_ocr_word *a, const struct grabit_ocr_word *b) {
	return rect_same_row(grabit_ocr_word_rect(a), grabit_ocr_word_rect(b));
}

#endif
