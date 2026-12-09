// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#ifndef GRABIT_HISTORY_INTERNAL_H
#define GRABIT_HISTORY_INTERNAL_H

#include <stdbool.h>

struct history_entry;

int hist_lock_open(void);
void hist_lock_close(int fd);
void hist_each_line(void (*fn)(char *line, void *ud), void *ud);
bool hist_entry_parse(const char *line, struct history_entry *e);
void hist_entry_free(struct history_entry *e);
void hist_drop_thumbs(const char *id);

#endif
