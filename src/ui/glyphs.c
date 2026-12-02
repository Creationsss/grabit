// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "ui/widgets.h"
#include "util/util.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <cairo/cairo-ft.h>
#include <fontconfig/fontconfig.h>

#ifdef HAVE_FRIBIDI
#include <fribidi.h>
#endif

#define GLYPH_CACHE 512

struct glyph_fonts {
	bool ready;
	FcPattern *pat;
	FcFontSet *set;
	cairo_font_face_t **faces;
	uint32_t cache_cp[GLYPH_CACHE];
	int cache_ix[GLYPH_CACHE];
};

static struct glyph_fonts fonts;

static void fonts_init(void) {
	if (fonts.ready) return;
	fonts.ready = true;
	for (size_t i = 0; i < GLYPH_CACHE; i++)
		fonts.cache_cp[i] = UINT32_MAX;
	if (!FcInit()) return;
	fonts.pat = FcNameParse((const FcChar8 *)"sans-serif");
	if (!fonts.pat) return;
	FcConfigSubstitute(NULL, fonts.pat, FcMatchPattern);
	FcDefaultSubstitute(fonts.pat);
	FcResult res;
	fonts.set = FcFontSort(NULL, fonts.pat, FcTrue, NULL, &res);
	if (fonts.set && fonts.set->nfont > 0) fonts.faces = calloc((size_t)fonts.set->nfont, sizeof *fonts.faces);
}

static bool font_has(int i, uint32_t cp) {
	FcCharSet *cs;
	return FcPatternGetCharSet(fonts.set->fonts[i], FC_CHARSET, 0, &cs) == FcResultMatch && FcCharSetHasChar(cs, cp);
}

static int font_for(uint32_t cp) {
	if (cp < 0x80 || !fonts.faces) return 0;
	size_t slot = cp % GLYPH_CACHE;
	if (fonts.cache_cp[slot] == cp) return fonts.cache_ix[slot];
	int ix = 0;
	if (!font_has(0, cp))
		for (int i = 1; i < fonts.set->nfont; i++)
			if (font_has(i, cp)) {
				ix = i;
				break;
			}
	fonts.cache_cp[slot] = cp;
	fonts.cache_ix[slot] = ix;
	return ix;
}

static cairo_font_face_t *face_at(int i) {
	if (i <= 0 || !fonts.faces) return NULL;
	if (!fonts.faces[i]) {
		FcPattern *p = FcFontRenderPrepare(NULL, fonts.pat, fonts.set->fonts[i]);
		if (!p) return NULL;
		cairo_font_face_t *f = cairo_ft_font_face_create_for_pattern(p);
		FcPatternDestroy(p);
		if (cairo_font_face_status(f) != CAIRO_STATUS_SUCCESS) {
			cairo_font_face_destroy(f);
			return NULL;
		}
		fonts.faces[i] = f;
	}
	return fonts.faces[i];
}

static bool plain(const char *s, size_t n) {
	for (size_t i = 0; i < n; i++)
		if ((unsigned char)s[i] >= 0x80) return false;
	return true;
}

#ifdef HAVE_FRIBIDI
static char *visual(const char *s, size_t n, size_t *out_n) {
	FriBidiChar *u = malloc((n + 1) * sizeof *u);
	if (!u) return NULL;
	FriBidiStrIndex len = fribidi_charset_to_unicode(FRIBIDI_CHAR_SET_UTF8, s, (FriBidiStrIndex)n, u);
	bool rtl = false;
	for (FriBidiStrIndex i = 0; i < len && !rtl; i++)
		rtl = FRIBIDI_IS_RTL(fribidi_get_bidi_type(u[i]));
	char *out = NULL;
	FriBidiCharType *types = rtl ? malloc((size_t)len * sizeof *types) : NULL;
	FriBidiBracketType *br = rtl ? malloc((size_t)len * sizeof *br) : NULL;
	FriBidiLevel *lv = rtl ? malloc((size_t)len * sizeof *lv) : NULL;
	FriBidiArabicProp *ar = rtl ? malloc((size_t)len * sizeof *ar) : NULL;
	if (types && br && lv && ar && (out = malloc((size_t)len * 4 + 1))) {
		FriBidiParType dir = FRIBIDI_PAR_ON;
		fribidi_get_bidi_types(u, len, types);
		fribidi_get_bracket_types(u, len, types, br);
		bool ok = fribidi_get_par_embedding_levels_ex(types, br, len, &dir, lv) != 0;
		if (ok) {
			fribidi_get_joining_types(u, len, ar);
			fribidi_join_arabic(types, len, lv, ar);
			fribidi_shape(FRIBIDI_FLAGS_DEFAULT | FRIBIDI_FLAGS_ARABIC, lv, len, ar, u);
			ok = fribidi_reorder_line(FRIBIDI_FLAGS_DEFAULT, types, len, 0, dir, lv, u, NULL) != 0;
		}
		if (ok) {
			*out_n = (size_t)fribidi_unicode_to_charset(FRIBIDI_CHAR_SET_UTF8, u, len, out);
		} else {
			free(out);
			out = NULL;
		}
	}
	free(types);
	free(br);
	free(lv);
	free(ar);
	free(u);
	return out;
}
#endif

static double runs(cairo_t *cr, const char *s, size_t n, bool show) {
	char stackbuf[512];
	char *vis = NULL;
#ifdef HAVE_FRIBIDI
	size_t vn = 0;
	if ((vis = visual(s, n, &vn))) {
		s = vis;
		n = vn;
	}
#endif
	fonts_init();
	cairo_font_face_t *base = cairo_font_face_reference(cairo_get_font_face(cr));
	double w = 0;
	for (size_t i = 0; i < n;) {
		uint32_t cp;
		size_t j = i + grabit_utf8_decode(s, n, i, &cp);
		int ix = font_for(cp);
		while (j < n) {
			size_t k = j + grabit_utf8_decode(s, n, j, &cp);
			if (font_for(cp) != ix) break;
			j = k;
		}
		size_t len = j - i;
		char *buf = len < sizeof stackbuf ? stackbuf : malloc(len + 1);
		if (buf) {
			memcpy(buf, s + i, len);
			buf[len] = '\0';
			cairo_font_face_t *f = face_at(ix);
			cairo_set_font_face(cr, f ? f : base);
			cairo_text_extents_t e;
			cairo_text_extents(cr, buf, &e);
			w += e.x_advance;
			if (show) cairo_show_text(cr, buf);
			if (buf != stackbuf) free(buf);
		}
		i = j;
	}
	cairo_set_font_face(cr, base);
	cairo_font_face_destroy(base);
	free(vis);
	return w;
}

double ui_text_advance_n(cairo_t *cr, const char *s, size_t n) {
	if (n == 0) return 0;
	if (!plain(s, n)) return runs(cr, s, n, false);
	char stackbuf[512];
	char *buf = n < sizeof stackbuf ? stackbuf : malloc(n + 1);
	if (!buf) return 0;
	memcpy(buf, s, n);
	buf[n] = '\0';
	cairo_text_extents_t e;
	cairo_text_extents(cr, buf, &e);
	if (buf != stackbuf) free(buf);
	return e.x_advance;
}

void ui_show_text(cairo_t *cr, const char *s) {
	size_t n = strlen(s);
	if (plain(s, n))
		cairo_show_text(cr, s);
	else
		runs(cr, s, n, true);
}
