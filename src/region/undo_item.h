// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_REGION_UNDO_ITEM_H
#define GRABIT_REGION_UNDO_ITEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "region/region.h"

enum undo_kind {
	UNDO_ANNO_ADD,
	UNDO_ANNO_READD,
	UNDO_ANNO_DELETE,
	UNDO_ANNO_REDELETE,
	UNDO_REGION,
	UNDO_ANNO_MOVE,
	UNDO_ANNO_GEOM,
	UNDO_ANNO_SIZE,
	UNDO_ANNO_COLOR,
};

struct undo_item {
	enum undo_kind kind;
	uint32_t group;
	union {
		struct {
			bool has;
			struct rect r;
		} region;
		struct {
			size_t idx;
			int32_t dx;
			int32_t dy;
		} move;
		struct {
			size_t idx;
			int32_t g[4];
		} geom;
		struct {
			size_t idx;
			int32_t width;
			int32_t font_size;
		} size;
		struct {
			size_t idx;
			uint32_t color;
		} color;
		struct {
			struct annotation a;
		} readd;
		struct {
			size_t idx;
			struct annotation a;
		} del;
	} u;
};

#endif
