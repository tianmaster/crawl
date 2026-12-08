/**
 * @file
 * @brief Helpers for drawing text UI on narrow screens. See ui-narrow.h.
**/

#include "AppHdr.h"

#include "ui-narrow.h"

#include "libutil.h"
#include "tilefont.h"
#include "ui.h"

#ifdef USE_TILE_LOCAL
 #include "tiles-build-specific.h"
#else
 #include "libconsole.h"
#endif

namespace ui
{
namespace narrow
{

#ifdef USE_TILE_LOCAL
static FontWrapper *crt_font()
{
    if (in_headless_mode() || !tiles.get_crt_font())
        return nullptr;
    return tiles.get_crt_font();
}
#endif

int screen_columns()
{
#ifdef USE_TILE_LOCAL
    const FontWrapper *font = crt_font();
    const int total = tiles.get_window_size().x;
    const int char_w = font ? max(1, (int)font->char_width()) : 0;
    if (total > 0 && char_w > 0)
        return max(1, total / char_w);
    return 80;
#else
    return max(1, get_number_of_cols());
#endif
}

int popup_width(int margin_cols, int max_cols)
{
    int cols = max(1, screen_columns() - margin_cols);
    if (max_cols > 0)
        cols = min(cols, max_cols);

#ifdef USE_TILE_LOCAL
    const FontWrapper *font = crt_font();
    if (font)
        return cols * (int)font->char_width();
#endif
    return cols;
}

void fit_one_line(Text &text)
{
    text.set_ellipsize(true);
#ifdef USE_TILE_LOCAL
    const FontWrapper *font = crt_font();
    text.max_size().height = font ? (int)font->char_height() : 1;
#else
    text.max_size().height = 1;
#endif
}

void fit_lines(Text &text, int max_lines)
{
    text.set_wrap_text(true);
    text.set_ellipsize(true);
#ifdef USE_TILE_LOCAL
    const FontWrapper *font = crt_font();
    text.max_size().height = font ? (int)font->char_height() * max_lines
                                  : max_lines;
#else
    text.max_size().height = max_lines;
#endif
}

formatted_string truncate(const formatted_string &fs, int width)
{
    if (width <= 0)
        return formatted_string();
    if (fs.empty())
        return fs;

#ifdef USE_TILE_LOCAL
    FontWrapper *font = crt_font();
    if (!font)
        return fs;

    if ((int)font->string_width(fs) <= width)
        return fs;

    // Fill a single line without reserving space for an overflow marker.
    return font->split(fs, width, font->char_height());
#else
    if (fs.width() <= width)
        return fs;

    return fs.chop(width);
#endif
}

formatted_string truncate(const formatted_string &fs)
{
    return truncate(fs, popup_width());
}

} // namespace narrow
} // namespace ui
