// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_OCR_H
#define GRABIT_OCR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct config;
struct grabit_buf;

int grabit_ocr_check(const char *bin);
int grabit_ocr_has_lang(const char *bin, const char *lang);
char *grabit_ocr_run(const char *bin, const char *path, const char *lang);
char *grabit_ocr_run_tsv(const char *bin, const char *path, const char *lang, int psm,
						 int thresh);

enum grabit_ocr_find {
	GRABIT_OCR_FOUND,
	GRABIT_OCR_CONFIGURED_MISSING,
	GRABIT_OCR_NOT_INSTALLED,
};

enum grabit_ocr_find grabit_ocr_find_bin(struct config *cfg, const char **out);
const char *grabit_ocr_lang(struct config *cfg);

struct grabit_ocr_word {
	int32_t x, y, w, h;
	int block, par, line;
	float conf;
	int votes;
	char *text;
};

struct grabit_ocr_words {
	struct grabit_ocr_word *v;
	size_t n;
};

int grabit_ocr_parse_tsv(const char *tsv, struct grabit_ocr_words *out);
int grabit_ocr_word_tsv(struct grabit_buf *b, const struct grabit_ocr_word *w);
void grabit_ocr_words_free(struct grabit_ocr_words *w);
int grabit_ocr_words_merge(struct grabit_ocr_words *base, struct grabit_ocr_words *extra);
bool grabit_ocr_is_bar(const char *s);

struct grabit_ocr_prune {
	float symbol_conf;
	float solo_conf;
	int passes;
	bool lone;
	bool sparse;
};

void grabit_ocr_words_prune(struct grabit_ocr_words *w, const struct grabit_ocr_prune *opt);
void grabit_ocr_words_vote(struct grabit_ocr_words *passes, size_t n);
int grabit_ocr_flatten(unsigned char *data, int w, int h, int stride);

struct grabit_translate_opts {
	const char *backend;
	const char *url;
	const char *api_key;
};

const char *grabit_translate_setup(struct config *cfg, const char *target,
								   struct grabit_translate_opts *opts);
bool grabit_translate_available(const struct grabit_translate_opts *opts);
char *grabit_translate(const char *text, const char *target,
					   const struct grabit_translate_opts *opts);
char *grabit_translate_libre(const char *text, const char *target,
							 const char *url, const char *api_key);
char *grabit_translate_deepl(const char *text, const char *target,
							 const char *url, const char *api_key);

#endif
