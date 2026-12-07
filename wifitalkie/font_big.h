// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// font_big.h — the home page's large font, for a channel or a callsign:
// capitals, figures and # - / ?, made by tools/make_big_font.py. See
// font_big.c.

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FONT_BIG_COLUMNS 32
#define FONT_BIG_HIGH 22         // its capitals
#define FONT_BIG_DEEP 23         // its rows

struct big_glyph {
	char c;
	uint8_t advance;             // from this letter's left to the next's
	uint8_t left;                // blank columns before the first drawn
	uint8_t wide;                // columns drawn
	uint32_t columns[FONT_BIG_COLUMNS];  // the lowest bit the top row
};

// c's letter; a small letter is its capital, and one it lacks a space
const struct big_glyph *font_big_glyph(char c);
int font_big_has(char c);

#ifdef __cplusplus
}
#endif
