/**
 * @file
 * @brief Mobile (Android) touch UI: radial action wheel + bottom quick bar.
 *
 * The gesture itself is detected in Java (DcssTouch.java) and arrives here as
 * a middle-button drag, because nothing else in crawl consumes that button.
 * Actions run by pushing plain keys into a small queue that
 * TilesFramework::getch_ck() drains, so the game sees ordinary input.
 *
 * Slots carry the game's own artwork (spells, abilities, commands) and the
 * game's own selection brackets; nothing is drawn behind them.
**/

#include "AppHdr.h"

#include "tiles_mobile.h"

#ifdef __ANDROID__

#include <cmath>
#include <deque>

#include "ability.h"
#include "cio.h"
#include "command.h"
#include "format.h"
#include "glwrapper.h"
#include "invent.h"
#include "macro.h"
#include "object-selector-type.h"
#include "player.h"
#include "prompt.h"
#include "rltiles/tiledef-gui.h"
#include "rltiles/tiledef-icons.h"
#include "rltiles/tiledef-main.h"
#include "species.h"
#include "spl-util.h"
#include "tilebuf.h"
#include "tilefont.h"
#include "tilepick.h"
#include "tiletex.h"
#include "tiles.h"
#include "tilesdl.h"
#include "windowmanager.h"

namespace
{

const double MOBILE_PI = 3.14159265358979323846;

enum mobile_kind
{
    MK_SPELL,
    MK_ABILITY,
    MK_COMMAND,
    MK_CATEGORY,    // opens one of the game's own menus
};

struct mobile_action
{
    mobile_kind  kind;
    string       name;      // full name, shown above the wheel
    string       label;     // hotkey as bound in the keymap
    TextureID    tex;       // which sheet the icon comes from
    tileidx_t    tile;      // 0 = no artwork for this action
    int          key1;      // first key of the sequence
    int          key2;      // second key, or 0
    ability_type abil;      // != NUM_ABILITIES: call the ability directly

    mobile_action()
        : kind(MK_COMMAND), tex(TEX_GUI), tile(0), key1(0), key2(0),
          abil(NUM_ABILITIES)
    {
    }
};

// The quick bar holds what you reach for every turn; the wheel holds the
// game's own menus, one level deep.
const int MAX_BAR_SPELLS = 6;
const int MAX_BAR_ABILS  = 2;

vector<mobile_action> s_bar;
vector<mobile_action> s_wheel;

deque<int> s_keys;

bool s_open = false;
int  s_cx, s_cy;        // wheel centre, pixels
int  s_sel = -1;        // highlighted wheel slot
int  s_turn = -99999;   // turn the action lists were built for
int  s_spell_no = -1;   // memorising a spell does not use a turn

int  s_win_w = 0, s_win_h = 0;
int  s_cell = 32;
int  s_slot = 54;
int  s_radius = 102;
int  s_bar_h = 48;

int  s_bar_hot = -1;    // slot under the finger while scrubbing the bar
bool s_bar_mid = false; // this drag arrived as a middle-button drag
bool s_bar_armed = false; // a press or a move started the current tap/drag

void add_command(vector<mobile_action> &out, command_type cmd,
                 const char *name)
{
    mobile_action a;
    a.kind  = MK_COMMAND;
    a.name  = name;
    a.key1  = encode_command_as_key(cmd);
    a.key2  = 0;

    // Not every command has artwork; those come back as the "TODO" tile.
    const tileidx_t tile = tileidx_command(cmd);
    a.tile = (tile == TILEG_TODO) ? 0 : tile;

    // Show whatever the keymap binds, not a letter of our choosing.
    const int hot = command_to_key(cmd);
    if (hot > 0)
        a.label = string(1, (char)hot);

    out.push_back(a);
}

void add_category(vector<mobile_action> &out, const char *name,
                  command_type cmd, TextureID tex, tileidx_t tile,
                  int key2 = 0)
{
    mobile_action a;
    a.kind = MK_CATEGORY;
    a.name = name;
    a.tex  = tex;
    a.tile = tile;
    a.key1 = encode_command_as_key(cmd);
    a.key2 = key2;

    const int hot = command_to_key(cmd);
    if (hot > 0)
        a.label = string(1, (char)hot);

    out.push_back(a);
}

void rebuild_actions()
{
    s_bar.clear();
    s_wheel.clear();

    // --- quick bar ---------------------------------------------------------
    for (int i = 0; i < MAX_KNOWN_SPELLS; ++i)
    {
        if ((int)s_bar.size() >= MAX_BAR_SPELLS)
            break;
        const spell_type sp = you.spells[i];
        if (sp == SPELL_NO_SPELL)
            continue;

        const char letter = index_to_letter(i);
        mobile_action a;
        a.kind  = MK_SPELL;
        a.name  = spell_title(sp);
        a.label = string(1, letter);
        a.tile  = tileidx_spell(sp);
        a.key1  = encode_command_as_key(CMD_CAST_SPELL);
        a.key2  = letter;
        s_bar.push_back(a);
    }

    const vector<talent> talents = your_talents();
    int added = 0;
    for (const talent &t : talents)
    {
        if (added >= MAX_BAR_ABILS)
            break;
        // Not something you want one stray tap away from.
        if (t.which == ABIL_RENOUNCE_RELIGION)
            continue;

        mobile_action a;
        a.kind  = MK_ABILITY;
        a.name  = ability_name(t.which);
        a.abil  = t.which;          // called directly, no menu in between
        a.tile  = tileidx_ability(t.which);
        if (t.hotkey > 0)
            a.label = string(1, (char)t.hotkey);
        s_bar.push_back(a);
        ++added;
    }

    add_command(s_bar, CMD_REST,    "Rest");
    add_command(s_bar, CMD_EXPLORE, "Explore");
    add_command(s_bar, CMD_WAIT,    "Wait");
    add_command(s_bar, CMD_PICKUP,  "Pick up");

    // --- wheel -------------------------------------------------------------
    // One level only: a category slot hands over to the stock menu. The spell
    // prompt is skipped with '*' so the list comes up straight away.
    if (you.spell_no)
    {
        add_category(s_wheel, "Spells", CMD_CAST_SPELL, TEX_GUI,
                     TILEG_CMD_CAST_SPELL, '*');
    }
    if (!talents.empty())
    {
        add_category(s_wheel, "Abilities", CMD_USE_ABILITY, TEX_GUI,
                     TILEG_CMD_USE_ABILITY);
    }
    add_category(s_wheel, "Items", CMD_DISPLAY_INVENTORY, TEX_GUI,
                 TILEG_CMD_DISPLAY_INVENTORY);
    if (any_items_of_type(OSEL_EVOKABLE))
    {
        add_category(s_wheel, "Evoke", CMD_EVOKE, TEX_DEFAULT,
                     TILE_UNSEEN_WAND);
    }
    if (any_items_of_type(OSEL_QUIVER_ACTION))
    {
        add_category(s_wheel, "Throw", CMD_FIRE_ITEM_NO_QUIVER, TEX_DEFAULT,
                     TILE_MI_DART0);
    }

    add_command(s_wheel, CMD_REST,    "Rest");
    add_command(s_wheel, CMD_EXPLORE, "Explore");
    add_command(s_wheel, CMD_PICKUP,  "Pick up");
}

void ensure_actions()
{
    if (!species::is_valid(you.species))
        return;
    if (s_turn == you.num_turns && s_spell_no == you.spell_no)
        return;
    s_turn = you.num_turns;
    s_spell_no = you.spell_no;
    rebuild_actions();
}

void activate(const mobile_action &a)
{
    // Abilities go through the same entry point the ability panel uses:
    // activate_talent() instead of "a" + letter, which would open the
    // full-screen ability menu first.
    if (a.abil != NUM_ABILITIES)
    {
        const talent tal = get_talent(a.abil);
        if (tal.which == ABIL_NON_ABILITY || !activate_talent(tal))
            flush_input_buffer(FLUSH_ON_FAILURE);

        // Tell the input loop the work is done but the turn still resolves.
        s_keys.push_back(CK_MOUSE_CMD);
        return;
    }

    if (a.key1)
        s_keys.push_back(a.key1);
    if (a.key2)
        s_keys.push_back(a.key2);
}

void update_geometry(int win_w, int win_h, int cell)
{
    s_win_w  = win_w;
    s_win_h  = win_h;
    if (cell > 0)
        s_cell = cell;
    s_slot   = s_cell * 17 / 10;
    s_radius = s_cell * 32 / 10;
    s_bar_h  = mobile_bar_height(s_cell);

    // Keep the ring from folding onto itself when there are many slots.
    const int n = (int)s_wheel.size();
    if (n > 2)
    {
        const int needed = (int)(n * s_slot / (2.0 * MOBILE_PI) * 1.15);
        s_radius = max(s_radius, needed);
    }
}

int bar_slot_width()
{
    return s_cell * 3 / 2;
}

int bar_y0()
{
    return s_win_h - s_bar_h;
}

bool in_bar(int px, int py)
{
    if (s_win_w <= 0 || s_bar.empty())
        return false;
    if (py < bar_y0() || py >= s_win_h)
        return false;
    return px >= 0 && px < (int)s_bar.size() * bar_slot_width();
}

int bar_index(int px, int py)
{
    if (!in_bar(px, py))
        return -1;
    const int idx = px / bar_slot_width();
    if (idx < 0 || idx >= (int)s_bar.size())
        return -1;
    return idx;
}

void wheel_slot_pos(int i, int n, int &x, int &y)
{
    const double angle = -MOBILE_PI / 2.0 + 2.0 * MOBILE_PI * i / n;
    x = s_cx + (int)(cos(angle) * s_radius);
    y = s_cy + (int)(sin(angle) * s_radius);
}

int hit_wheel(int px, int py)
{
    const int n = (int)s_wheel.size();
    if (n == 0)
        return -1;

    const double dx = px - s_cx;
    const double dy = py - s_cy;
    const double dist = sqrt(dx * dx + dy * dy);

    // Dead zone in the middle cancels.
    if (dist < s_cell * 0.9)
        return -1;
    // Far outside the ring: no selection either.
    if (dist > s_radius * 1.6)
        return -1;

    // Sectors are radial: slot 0 is straight up, going clockwise.
    double angle = atan2(dy, dx) + MOBILE_PI / 2.0;
    while (angle < 0)
        angle += 2.0 * MOBILE_PI;

    return ((int)(angle / (2.0 * MOBILE_PI / n) + 0.5)) % n;
}

void open_wheel(int px, int py)
{
    ensure_actions();
    if (s_wheel.empty() || s_win_w <= 0)
        return;

    // Keep the ring on screen.
    const int margin = s_radius + s_slot / 2;
    s_cx = max(margin, min(px, s_win_w - margin));
    s_cy = max(margin, min(py, s_win_h - margin));
    s_open = true;
    s_sel = -1;
}

void close_wheel()
{
    s_open = false;
    s_sel = -1;
}

// One game tile, scaled to `size`. No plate is drawn behind it: the command,
// spell and ability artwork already carries its own frame.
void draw_tile(TextureID tex_id, tileidx_t tile, int x, int y, int size)
{
    const ImageManager *im = tiles.get_image_manager();
    if (!im || !tile || size <= 0)
        return;

    const TilesTexture &tex = im->get_texture(tex_id);
    const tile_info &inf = tex.get_info(tile);
    const int base = max(inf.width, inf.height);
    if (!base)
        return;

    TileBuffer buf(&tex);
    buf.add(tile, 0, 0, 0, 0, false, -1, base, base);
    glmanager->set_transform(GLW_3VF(x, y, 0), GLW_3VF(size, size, 1));
    buf.draw();
    glmanager->reset_transform();
}

void draw_label(FontWrapper *font, const string &label, int x, int y,
                int w, int h)
{
    if (label.empty())
        return;

    formatted_string fs(label, LIGHTGREY);
    const int tx = x + w - (int)font->string_width(fs) - 3;
    const int ty = y + h - (int)font->char_height() - 1;

    // Shadow first: the icons are transparent, so the letter can land on
    // anything.
    font->render_string(tx + 1, ty + 1, formatted_string(label, BLACK));
    font->render_string(tx, ty, fs);
}

void draw_slot(FontWrapper *font, const mobile_action &a,
               int x, int y, int w, int h, bool selected, bool with_label)
{
    if (a.tile)
    {
        const int size = min(w, h) * (selected ? 94 : 86) / 100;
        draw_tile(a.tex, a.tile, x + (w - size) / 2, y + (h - size) / 2, size);
    }
    else
    {
        // No artwork for this one (pick up has none): the name stands in.
        const string &txt = a.name.empty() ? a.label : a.name;
        formatted_string fs(txt, LIGHTGREY);
        const int tx = x + (w - (int)font->string_width(fs)) / 2;
        const int ty = y + (h - (int)font->char_height()) / 2;
        font->render_string(tx + 1, ty + 1, formatted_string(txt, BLACK));
        font->render_string(tx, ty, fs);
        with_label = false;
    }

    // The game's own selection brackets, straight out of icons.png.
    if (selected)
        draw_tile(TEX_ICONS, TILEI_CURSOR, x, y, max(w, h));

    if (with_label)
        draw_label(font, a.label, x, y, w, h);
}

void draw_ring(int radius, const VColour &col, int width)
{
    VertBuffer ring(false, true, nullptr, GLW_LINES);
    const int segments = 48;

    for (int i = 0; i < segments; ++i)
    {
        const double a0 = 2.0 * MOBILE_PI * i / segments;
        const double a1 = 2.0 * MOBILE_PI * (i + 1) / segments;
        for (int k = 0; k < width; ++k)
        {
            GLWPrim seg((float)(s_cx + cos(a0) * (radius + k)),
                        (float)(s_cy + sin(a0) * (radius + k)),
                        (float)(s_cx + cos(a1) * (radius + k)),
                        (float)(s_cy + sin(a1) * (radius + k)));
            seg.set_col(col);
            ring.add_primitive(seg);
        }
    }
    ring.draw();
}

void draw_wheel(FontWrapper *font)
{
    // No scrim: the slots carry their own frames, and a flat fill does not
    // survive the GLES layer reliably anyway.
    draw_ring(s_radius, VColour(160, 140, 96, 200), 1);
    // Hollow centre: releasing here cancels.
    draw_ring(s_cell * 55 / 100, VColour(120, 120, 120, 150), 1);

    const int n = (int)s_wheel.size();
    for (int i = 0; i < n; ++i)
    {
        int sx, sy;
        wheel_slot_pos(i, n, sx, sy);
        draw_slot(font, s_wheel[i], sx - s_slot / 2, sy - s_slot / 2,
                  s_slot, s_slot, i == s_sel, false);
    }

    if (s_sel >= 0)
    {
        formatted_string fs(s_wheel[s_sel].name, WHITE);
        const int width = (int)font->string_width(fs);
        int tx = s_cx - width / 2;
        tx = max(4, min(tx, s_win_w - 4 - width));
        font->render_string(tx + 1, 9, formatted_string(s_wheel[s_sel].name,
                                                        BLACK));
        font->render_string(tx, 8, fs);
    }
}

void draw_bar(FontWrapper *font)
{
    const int n = (int)s_bar.size();
    if (n == 0 || s_win_w <= 0)
        return;

    const int w = bar_slot_width();
    const int shown = min(n, max(1, s_win_w / w));
    const int y0 = bar_y0();

    for (int i = 0; i < shown; ++i)
        draw_slot(font, s_bar[i], i * w, y0, w, s_bar_h, i == s_bar_hot,
                  true);

    if (shown < n)
        font->render_string(shown * w + 4,
                            y0 + (s_bar_h - (int)font->char_height()) / 2,
                            formatted_string("...", LIGHTGREY));
}

} // namespace

// Tall enough for a fingertip, short enough to leave the messages usable.
int mobile_bar_height(int cell)
{
    if (cell <= 0)
        cell = 32;
    return cell * 3 / 2;
}

bool mobile_handle_event(const wm_event &ev)
{
    if (ev.type != WME_MOUSEMOTION
        && ev.type != WME_MOUSEBUTTONDOWN
        && ev.type != WME_MOUSEBUTTONUP)
    {
        return false;
    }

    const wm_mouse_event &m = ev.mouse_event;
    const bool middle = m.button == wm_mouse_event::MIDDLE;

    if (s_open)
    {
        if (m.event == wm_mouse_event::MOVE)
        {
            s_sel = hit_wheel(m.px, m.py);
            return true;
        }
        if (middle)
        {
            s_sel = hit_wheel(m.px, m.py);
            if (m.event == wm_mouse_event::RELEASE)
            {
                if (s_sel >= 0)
                    activate(s_wheel[s_sel]);
                close_wheel();
            }
            return true;
        }
        if (m.event == wm_mouse_event::PRESS)
            close_wheel();
        return true;
    }

    // Quick bar. Java sends no press for a plain tap and none for a drag
    // either (it only synthesises one on finger-up, and only for a tap), so
    // the slot is chosen by the release position while the highlight follows
    // the finger. Activation only happens once per press/drag: without the
    // armed flag a second synthetic release fires the same slot twice.
    switch (m.event)
    {
    case wm_mouse_event::MOVE:
        if (in_bar(m.px, m.py))
        {
            s_bar_hot = bar_index(m.px, m.py);
            s_bar_armed = true;
            return true;
        }
        if (s_bar_hot >= 0)
        {
            s_bar_hot = -1;     // slid off the bar: nothing will fire
            return true;
        }
        return false;

    case wm_mouse_event::PRESS:
        if (in_bar(m.px, m.py))
        {
            // A slow drag that started on the bar arrives as a middle-button
            // drag; keep it here instead of opening the wheel under the finger.
            s_bar_mid = middle;
            s_bar_armed = true;
            s_bar_hot = bar_index(m.px, m.py);
            return true;
        }
        break;

    case wm_mouse_event::RELEASE:
        if (s_bar_armed || s_bar_mid)
        {
            const int idx = in_bar(m.px, m.py) ? bar_index(m.px, m.py) : -1;
            s_bar_armed = false;
            s_bar_mid = false;
            s_bar_hot = -1;
            if (idx >= 0 && idx < (int)s_bar.size())
                activate(s_bar[idx]);
            return true;
        }
        break;

    default:
        break;
    }

    if (middle && m.event == wm_mouse_event::PRESS)
    {
        open_wheel(m.px, m.py);
        return true;
    }

    return false;
}

int mobile_take_key()
{
    if (s_keys.empty())
        return 0;
    const int key = s_keys.front();
    s_keys.pop_front();
    return key;
}

void mobile_render(int win_w, int win_h, int cell, bool normal_layer)
{
    update_geometry(win_w, win_h, cell);
    if (!normal_layer)
        return;

    FontWrapper *font = tiles.get_tip_font();
    if (!font)
        return;

    // The Android GLES layer swallows draws that land before the first text
    // pass of a frame's overlay, so spend that pass on an off-screen space.
    font->render_string(-40, -40, formatted_string(" "));

    ensure_actions();
    draw_bar(font);
    if (s_open)
        draw_wheel(font);
}

#endif
