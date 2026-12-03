// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#include "ocr/ocr.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define FLAT_RADIUS 20
#define FLAT_BLOCK 8
#define FLAT_STROKE 15
#define FLAT_MIN_SIDE 8
#define FLAT_LANES 16
#define FLAT_REACH 3
#define FLAT_FLOOR 40.0f
#define FLAT_GAIN 0.8f

static int clampi(int v, int lo, int hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

static void box_blur(float *a, float *tmp, float *col, int w, int h, int r) {
	float k = 1.0f / (float)((2 * r + 1) * (2 * r + 1));
	for (int y = 0; y < h; y++) {
		const float *s = a + (size_t)y * w;
		float *d = tmp + (size_t)y * w;
		float sum = 0;
		for (int i = -r; i <= r; i++)
			sum += s[clampi(i, 0, w - 1)];
		for (int x = 0; x < w; x++) {
			d[x] = sum;
			sum += s[clampi(x + r + 1, 0, w - 1)] - s[clampi(x - r, 0, w - 1)];
		}
	}
	memset(col, 0, (size_t)w * sizeof *col);
	for (int i = -r; i <= r; i++) {
		const float *s = tmp + (size_t)clampi(i, 0, h - 1) * w;
		for (int x = 0; x < w; x++)
			col[x] += s[x];
	}
	for (int y = 0; y < h; y++) {
		float *d = a + (size_t)y * w;
		const float *add = tmp + (size_t)clampi(y + r + 1, 0, h - 1) * w;
		const float *sub = tmp + (size_t)clampi(y - r, 0, h - 1) * w;
		for (int x = 0; x < w; x++) {
			d[x] = col[x] * k;
			col[x] += add[x] - sub[x];
		}
	}
}

static void run_max(const float *src, float *dst, float *f, float *b, int n, size_t step,
					int lanes, size_t ls, int k) {
	int r = k / 2;
	for (int s0 = 0; s0 < n; s0 += k) {
		int e0 = s0 + k < n ? s0 + k : n;
		for (int l = 0; l < lanes; l++) {
			f[s0 * lanes + l] = src[(size_t)s0 * step + l * ls];
			b[(e0 - 1) * lanes + l] = src[(size_t)(e0 - 1) * step + l * ls];
		}
		for (int i = s0 + 1; i < e0; i++)
			for (int l = 0; l < lanes; l++)
				f[i * lanes + l] = fmaxf(f[(i - 1) * lanes + l], src[(size_t)i * step + l * ls]);
		for (int i = e0 - 2; i >= s0; i--)
			for (int l = 0; l < lanes; l++)
				b[i * lanes + l] = fmaxf(b[(i + 1) * lanes + l], src[(size_t)i * step + l * ls]);
	}
	for (int i = 0; i < n; i++) {
		int lo = i - r, up = i + r;
		if (lo >= 0 && up < n) {
			for (int l = 0; l < lanes; l++)
				dst[(size_t)i * step + l * ls] = fmaxf(b[lo * lanes + l], f[up * lanes + l]);
			continue;
		}
		lo = lo < 0 ? 0 : lo;
		up = up > n - 1 ? n - 1 : up;
		for (int l = 0; l < lanes; l++) {
			float v = src[(size_t)lo * step + l * ls];
			for (int j = lo + 1; j <= up; j++)
				v = fmaxf(v, src[(size_t)j * step + l * ls]);
			dst[(size_t)i * step + l * ls] = v;
		}
	}
}

static void negate(float *a, size_t n) {
	for (size_t i = 0; i < n; i++)
		a[i] = -a[i];
}

static void extreme(float *a, float *tmp, float *f, float *b, int w, int h, int k, bool hi) {
	if (!hi) negate(a, (size_t)w * h);
	for (int y = 0; y < h; y += FLAT_LANES) {
		int lanes = h - y < FLAT_LANES ? h - y : FLAT_LANES;
		run_max(a + (size_t)y * w, tmp + (size_t)y * w, f, b, w, 1, lanes, (size_t)w, k);
	}
	for (int x = 0; x < w; x += FLAT_LANES) {
		int lanes = w - x < FLAT_LANES ? w - x : FLAT_LANES;
		run_max(tmp + x, a + x, f, b, h, (size_t)w, lanes, 1, k);
	}
	if (!hi) negate(a, (size_t)w * h);
}

static float *block_max(const float *dev, int w, int h, int *bw, int *bh) {
	int nw = (w + FLAT_BLOCK - 1) / FLAT_BLOCK, nh = (h + FLAT_BLOCK - 1) / FLAT_BLOCK;
	float *mean = calloc((size_t)nw * nh, sizeof *mean);
	float *mx = calloc((size_t)nw * nh, sizeof *mx);
	if (!mean || !mx) {
		free(mean);
		free(mx);
		return NULL;
	}
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			mean[(size_t)(y / FLAT_BLOCK) * nw + x / FLAT_BLOCK] += dev[(size_t)y * w + x];
	for (int by = 0; by < nh; by++)
		for (int bx = 0; bx < nw; bx++) {
			int cw = (bx + 1) * FLAT_BLOCK > w ? w - bx * FLAT_BLOCK : FLAT_BLOCK;
			int ch = (by + 1) * FLAT_BLOCK > h ? h - by * FLAT_BLOCK : FLAT_BLOCK;
			mean[(size_t)by * nw + bx] /= (float)(cw * ch);
		}
	for (int by = 0; by < nh; by++)
		for (int bx = 0; bx < nw; bx++) {
			float m = 0;
			for (int y = clampi(by - FLAT_REACH, 0, nh - 1); y <= clampi(by + FLAT_REACH, 0, nh - 1); y++)
				for (int x = clampi(bx - FLAT_REACH, 0, nw - 1); x <= clampi(bx + FLAT_REACH, 0, nw - 1); x++)
					if (mean[(size_t)y * nw + x] > m) m = mean[(size_t)y * nw + x];
			mx[(size_t)by * nw + bx] = m;
		}
	free(mean);
	*bw = nw;
	*bh = nh;
	return mx;
}

struct span {
	int a, b;
	float t;
};

static float up_coord(int x, int f, int n, int *x0, int *x1) {
	int x2 = 2 * x + 1 - f;
	int lo = x2 < 0 ? -1 : x2 / (2 * f);
	*x0 = clampi(lo, 0, n - 1);
	*x1 = clampi(lo + 1, 0, n - 1);
	return (float)(x2 - lo * 2 * f) / (float)(2 * f);
}

static void spans(struct span *sp, int w, int f, int n) {
	for (int x = 0; x < w; x++)
		sp[x].t = up_coord(x, f, n, &sp[x].a, &sp[x].b);
}

static float lerp_span(const float *row, struct span s) {
	return row[s.a] * (1 - s.t) + row[s.b] * s.t;
}

static void interp_row(const float *m, int bw, int bh, int f, int y, float *out) {
	int y0, y1;
	float ty = up_coord(y, f, bh, &y0, &y1);
	const float *ra = m + (size_t)y0 * bw, *rb = m + (size_t)y1 * bw;
	for (int x = 0; x < bw; x++)
		out[x] = ra[x] * (1 - ty) + rb[x] * ty;
}

static void halve(const float *g, int w, int h, float *out) {
	int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
	for (int y = 0; y < h2; y++)
		for (int x = 0; x < w2; x++) {
			int xa = 2 * x, ya = 2 * y, xb = xa + 1 < w ? xa + 1 : xa, yb = ya + 1 < h ? ya + 1 : ya;
			out[(size_t)y * w2 + x] = (g[(size_t)ya * w + xa] + g[(size_t)ya * w + xb] +
									   g[(size_t)yb * w + xa] + g[(size_t)yb * w + xb]) *
									  0.25f;
		}
}

static void background(const float *g, float *bg, float *a, float *b, float *tmp, float *col, int w,
					   int h) {
	static const float sigma[] = {80.0f, 40.0f, 20.0f};
	size_t n = (size_t)w * h;
	memcpy(bg, g, n * sizeof *bg);
	box_blur(bg, tmp, col, w, h, FLAT_RADIUS);
	for (size_t s = 0; s < sizeof sigma / sizeof *sigma; s++) {
		for (size_t i = 0; i < n; i++) {
			float d = (g[i] - bg[i]) / sigma[s];
			a[i] = expf(-d * d);
			b[i] = a[i] * g[i];
		}
		box_blur(a, tmp, col, w, h, FLAT_RADIUS);
		box_blur(b, tmp, col, w, h, FLAT_RADIUS);
		for (size_t i = 0; i < n; i++)
			bg[i] = a[i] > 1e-6f ? b[i] / a[i] : bg[i];
	}
}

static void ink(const float *g, float *d, int w, int h, float *pool, float *col, size_t line,
				struct span *sp) {
	int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
	size_t n2 = (size_t)w2 * h2;
	float *g2 = pool, *bg = pool + n2, *cl = pool + 2 * n2, *op = pool + 3 * n2, *tmp = pool + 4 * n2;
	halve(g, w, h, g2);
	background(g2, bg, cl, op, tmp, col, w2, h2);
	memcpy(cl, g2, n2 * sizeof *cl);
	memcpy(op, g2, n2 * sizeof *op);
	extreme(cl, tmp, col, col + line, w2, h2, FLAT_STROKE, true);
	extreme(cl, tmp, col, col + line, w2, h2, FLAT_STROKE, false);
	extreme(op, tmp, col, col + line, w2, h2, FLAT_STROKE, false);
	extreme(op, tmp, col, col + line, w2, h2, FLAT_STROKE, true);
	float *rb = tmp, *rc = tmp + w2, *ro = tmp + 2 * w2;
	spans(sp, w, 2, w2);
	for (int y = 0; y < h; y++) {
		interp_row(bg, w2, h2, 2, y, rb);
		interp_row(cl, w2, h2, 2, y, rc);
		interp_row(op, w2, h2, 2, y, ro);
		for (int x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			float b = lerp_span(rb, sp[x]), c = lerp_span(rc, sp[x]), o = lerp_span(ro, sp[x]);
			d[i] = fminf(fabsf(g[i] - b), fmaxf(c - g[i], g[i] - o));
		}
	}
}

int grabit_ocr_flatten(unsigned char *data, int w, int h, int stride) {
	if (w < FLAT_MIN_SIDE || h < FLAT_MIN_SIDE) return -1;
	size_t n = (size_t)w * h, n2 = (size_t)((w + 1) / 2) * ((h + 1) / 2);
	size_t line = (size_t)(w > h ? w : h) * FLAT_LANES;
	float *g = malloc(n * sizeof *g), *d = malloc(n * sizeof *d);
	float *pool = malloc(n2 * 5 * sizeof *pool), *col = malloc(line * 2 * sizeof *col);
	struct span *sp = malloc((size_t)w * sizeof *sp);
	int rc = -1;
	if (!g || !d || !pool || !col || !sp) goto out;
	for (int y = 0; y < h; y++) {
		const uint32_t *row = (const uint32_t *)(data + (size_t)y * stride);
		for (int x = 0; x < w; x++)
			g[(size_t)y * w + x] = (float)(row[x] & 0xff);
	}
	ink(g, d, w, h, pool, col, line, sp);
	int bw, bh;
	float *mx = block_max(d, w, h, &bw, &bh);
	if (!mx) goto out;
	spans(sp, w, FLAT_BLOCK, bw);
	for (int y = 0; y < h; y++) {
		uint32_t *row = (uint32_t *)(data + (size_t)y * stride);
		interp_row(mx, bw, bh, FLAT_BLOCK, y, col);
		const float *dr = d + (size_t)y * w;
		for (int x = 0; x < w; x++) {
			float lim = lerp_span(col, sp[x]) * FLAT_GAIN;
			float v = 255.0f * dr[x] / (lim > FLAT_FLOOR ? lim : FLAT_FLOOR);
			uint32_t o = 255u - (uint32_t)(v > 255.0f ? 255.0f : v);
			row[x] = (row[x] & 0xff000000u) | (o << 16) | (o << 8) | o;
		}
	}
	free(mx);
	rc = 0;
out:
	free(g);
	free(d);
	free(pool);
	free(col);
	free(sp);
	return rc;
}
