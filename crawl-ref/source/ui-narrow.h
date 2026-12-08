/**
 * @file
 * @brief Helpers for drawing text UI on narrow screens (phones, big fonts).
 *
 * The game's text UI was written for a 80x24 console. On phones the same UI
 * has to work in roughly half that width, with a proportionally much larger
 * font. This module collects the handful of primitives that every affected
 * popup needs, so that the "make it fit" policy lives in one place instead of
 * being re-invented (with slightly different magic numbers) in every caller.
 *
 * Repeated list entries may use one line; titles and information labels use
 * up to two lines. Text is clipped without an overflow marker so even narrow
 * columns can use all their space for meaningful characters.
**/

#pragma once

#include "format.h"

namespace ui
{

class Text;

namespace narrow
{

/// Number of character cells the screen can show horizontally.
int screen_columns();

/// Width of a popup's content area, in the same units as widget regions.
/// @param margin_cols cells to leave free for the popup frame.
/// @param max_cols never report more than this many cells (0 = no cap).
int popup_width(int margin_cols = 4, int max_cols = 80);

/// Limit @p text to one line, clipping without an overflow marker.
void fit_one_line(Text &text);

/// Let @p text wrap, but never grow past @p max_lines lines; anything that
/// does not fit in the last line is dropped without an overflow marker.
void fit_lines(Text &text, int max_lines);

/// Cut @p fs to @p width units (pixels when tiled), without a marker.
formatted_string truncate(const formatted_string &fs, int width);

/// Same, using the full width of a popup as the limit.
formatted_string truncate(const formatted_string &fs);

} // namespace narrow
} // namespace ui
