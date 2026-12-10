#include "AppHdr.h"

#ifdef __ANDROID__

#include "tiles_mobile.h"

#include <cmath>
#include <cstdint>
#include <mutex>

#include <jni.h>
#include <SDL.h>

#include "ability.h"
#include "cio.h"
#include "command.h"
#include "glwrapper.h"
#include "item-name.h"
#include "macro.h"
#include "player.h"
#include "prompt.h"
#include "rltiles/tiledef-gui.h"
#include "rltiles/tiledef-icons.h"
#include "rltiles/tiledef-main.h"
#include "spl-cast.h"
#include "spl-util.h"
#include "tilebuf.h"
#include "tilefont.h"
#include "tilepick.h"
#include "tilesdl.h"
#include "tiles-build-specific.h"
#include "tilereg-cmd.h"
#include "windowmanager.h"

namespace
{

// These values match DcssTouch and the launcher's wheel action list.
enum touch_zone { PLAYFIELD, PLAYER, QUICK_BAR, TOUCH_KEYS, TOUCH_SKILLS };
enum touch_phase { START, MOVE, RELEASE, CANCEL };
const int event_tag = 0x4354;
const int wheel_slots = 8;
const double pi = 3.14159265358979323846;

struct action
{
    string name;
    command_type cmd;
    tileidx_t tile;
    spell_type spell;
    ability_type ability;
    int item_slot;
    TextureID texture;

    action(string label, command_type command, tileidx_t icon, spell_type sp,
           ability_type talent, int slot = -1, TextureID sheet = TEX_GUI)
        : name(std::move(label)), cmd(command), tile(icon), spell(sp),
          ability(talent), item_slot(slot), texture(sheet)
    {
    }
};
const int default_bindings[] = { 0, 3, 1, 6, 9, 5, 7, 2 };
const int bar_controls = 2;
const int bar_menu = -2;
const int bar_keyboard = -3;
const action menu_action = { "Menu", CMD_GAME_MENU, TILEG_CMD_GAME_MENU,
                             SPELL_NO_SPELL, NUM_ABILITIES };

const action choices[] = {
    { "Spells", CMD_CAST_SPELL, TILEG_CMD_CAST_SPELL, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Abilities", CMD_USE_ABILITY, TILEG_CMD_USE_ABILITY, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Items", CMD_DISPLAY_INVENTORY, TILEG_CMD_DISPLAY_INVENTORY, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Evoke", CMD_EVOKE, TILEG_EVOCATIONS_ON, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Throw", CMD_FIRE_ITEM_NO_QUIVER, TILEG_CMD_AUTOFIGHT, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Rest", CMD_REST, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Explore", CMD_EXPLORE, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Look", CMD_LOOK_AROUND, TILEG_CMD_LOOKUP_HELP, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Wait", CMD_WAIT, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Map", CMD_DISPLAY_MAP, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Keyboard", CMD_TOGGLE_KEYBOARD, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Empty", CMD_NO_CMD, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Quaff", CMD_QUAFF, TILE_POTION_OFFSET_1, SPELL_NO_SPELL,
      NUM_ABILITIES, -1, TEX_DEFAULT },
    { "Read", CMD_READ, TILE_SCROLL, SPELL_NO_SPELL,
      NUM_ABILITIES, -1, TEX_DEFAULT },
};

// Layout and gesture state belong to the SDL thread. Only the published
// hit regions cross threads, and configuration is set before SDL starts.
struct hit_regions
{
    int player_x = -1, player_y = -1, player_half = 0;
    int view_width = 0, view_height = 0;
    int left = 0, top = 0, right = 0, key_left = 0;

    int x(float relative) const { return relative * view_width; }
    int y(float relative) const { return relative * view_height; }

    touch_zone at(int x, int y) const
    {
        if (x >= left && x < right && y >= top && y < view_height)
            return QUICK_BAR;
        if (player_half > 0 && abs(x - player_x) <= player_half
            && abs(y - player_y) <= player_half)
        {
            return PLAYER;
        }
        return PLAYFIELD;
    }
};

std::mutex hit_lock;
hit_regions published;
int skill_x, skill_y, skill_w, skill_h;
int wheel_icon_percent = 150, bar_icon_percent = 100;
int icon_tile = 32;
hit_regions regions;
bool waiting = false;
bool wheel_enabled = true, bar_enabled = true;
int bindings[wheel_slots];
int width = 0, height = 0, cell = 32, bar_height = 0;
int origin_x = 0, origin_y = 0, center_x = 0, center_y = 0;
int radius = 0, slot_size = 0;
int selected = -1;
touch_zone gesture = PLAYFIELD;
vector<action> bar;
int bar_offset = 0;
int bar_start_offset = 0;
int bar_pressed = -1;
bool bar_drag = false;

int bar_visible()
{
    if (!bar_height)
        return 0;
    const int capacity = min(8, max(bar_controls + 1,
                                    (width - bar_height) / bar_height));
    return min<int>(bar.size(), capacity - bar_controls);
}

int bar_max_offset()
{
    return max(0, (int)bar.size() - bar_visible());
}

void publish()
{
    const std::lock_guard<std::mutex> lock(hit_lock);
    published = regions;
}

void rebuild_bar()
{
    bar.clear();
    if (!bar_height)
        return;

    // Match the cast and abilities menus. Consumables follow the same order
    // and filters as the WebTiles action panel.
    for (int slot : you.spell_letter_table)
    {
        if (slot < 0)
            continue;
        const spell_type spell = you.spells[slot];
        if (spell != SPELL_NO_SPELL)
            bar.push_back({ spell_title(spell), CMD_CAST_SPELL, tileidx_spell(spell),
                            spell, NUM_ABILITIES });
    }
    for (const talent &tal : your_talents())
    {
        if (tal.which != ABIL_RENOUNCE_RELIGION)
            bar.push_back({ ability_name(tal.which), CMD_USE_ABILITY,
                            tileidx_ability(tal.which), SPELL_NO_SPELL, tal.which });
    }

    vector<pair<int, int>> items;
    const object_class_type panel_types[] = {
        OBJ_WANDS, OBJ_SCROLLS, OBJ_POTIONS, OBJ_MISCELLANY
    };
    for (int i = 0; i < ENDOFPACK; ++i)
    {
        const item_def &item = you.inv[i];
        if (!item.defined() || !item.is_identified())
            continue;
        const auto type = find(begin(panel_types), end(panel_types), item.base_type);
        if (type != end(panel_types))
        {
            const int order = type - begin(panel_types);
            items.emplace_back(order * 5 + item_action_panel_priority(item), i);
        }
    }
    sort(items.begin(), items.end());
    for (const auto &entry : items)
    {
        const int slot = entry.second;
        const item_def &item = you.inv[slot];
        bar.push_back({ item.name(DESC_PLAIN), CMD_EVOKE, tileidx_item(item),
                        SPELL_NO_SPELL, NUM_ABILITIES, slot, TEX_DEFAULT });
    }

    if (bar.empty())
    {
        bar.push_back(choices[6]);
        bar.push_back(choices[5]);
    }
    bar_offset = min(bar_offset, bar_max_offset());
}

int bar_index(int x, int y)
{
    if (regions.at(x, y) != QUICK_BAR)
        return -1;

    const int slot = (x - regions.left) / bar_height;
    if (slot < bar_visible())
        return bar_offset + slot;
    return slot == bar_visible() ? bar_menu : bar_keyboard;
}

void update_bar_drag(int x, int y)
{
    const int dx = x - origin_x;
    const int dy = y - origin_y;
    if (!bar_drag && abs(dx) >= max(1, bar_height / 3) && abs(dx) > abs(dy))
        bar_drag = true;
    if (bar_drag)
    {
        const int steps = (abs(dx) + bar_height * 2 / 3) / bar_height;
        const int offset = bar_start_offset + (dx < 0 ? steps : -steps);
        bar_offset = max(0, min(offset, bar_max_offset()));
        selected = -1;
    }
    else
    {
        const int target = bar_index(x, y);
        selected = target == bar_pressed ? target : -1;
    }
}

int wheel_index(int x, int y)
{
    const double dx = x - origin_x;
    const double dy = y - origin_y;
    const double dist = hypot(dx, dy);
    if (dist < radius * 0.43 || dist > radius * 1.8)
        return -1;
    const int index = (int)lround((atan2(dy, dx) + pi / 2) * wheel_slots / (2 * pi));
    const int slot = (index + wheel_slots) % wheel_slots;
    return choices[bindings[slot]].cmd == CMD_NO_CMD ? -1 : slot;
}

int activate(const action &a)
{
    if (a.item_slot >= 0)
    {
        if (you.inv[a.item_slot].defined())
            tile_item_use(a.item_slot);
        return CK_MOUSE_CMD;
    }
    if (a.cmd == CMD_CAST_SPELL)
    {
        if (tile_command_not_applicable(CMD_CAST_SPELL, true))
            return 0;
        spell_type spell = a.spell;
        if (spell == SPELL_NO_SPELL)
        {
            const int letter = list_spells(true, true, false);
            if (!letter)
                return 0;
            spell = get_spell_by_letter(letter);
            if (spell == SPELL_NO_SPELL)
                return 0;
        }
        if (cast_a_spell(false, spell) == spret::abort)
            flush_input_buffer(FLUSH_ON_FAILURE);
        return CK_MOUSE_CMD;
    }
    if (a.ability != NUM_ABILITIES)
    {
        if (tile_command_not_applicable(CMD_USE_ABILITY, true))
            return 0;
        const talent tal = get_talent(a.ability);
        if (tal.which == ABIL_NON_ABILITY || !activate_talent(tal))
            flush_input_buffer(FLUSH_ON_FAILURE);
        return CK_MOUSE_CMD;
    }
    return encode_command_as_key(a.cmd);
}

void draw_tile(tileidx_t tile, TextureID tex_id, int x, int y, int size)
{
    const TilesTexture &tex = tiles.get_image_manager()->get_texture(tex_id);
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

void draw_text(FontWrapper &font, const string &name, int x, int y, int w, int h)
{
    formatted_string label(name, WHITE);
    const int tx = x + max(0, (w - (int)font.string_width(label)) / 2);
    const int ty = y + (h - (int)font.char_height()) / 2;
    font.render_string(tx + 1, ty + 1,
                       formatted_string(name, BLACK));
    font.render_string(tx, ty, label);
}

void draw_slot(const action &a, int x, int y, int pitch, int icon_size, bool hot)
{
    if (a.cmd == CMD_NO_CMD)
        return;
    const tileidx_t tile = a.tile ? a.tile : tileidx_command(a.cmd);
    const int size = max(1, min(pitch, icon_size));
    const int inset = (pitch - size) / 2;
    if (a.texture == TEX_DEFAULT)
    {
        // Match the GUI command tile's 28-pixel bevel on a 32-pixel canvas.
        const float unit = size / 32.0f;
        const float left = x + inset + 2 * unit, top = y + inset + 2 * unit;
        const float right = left + 28 * unit, bottom = top + 28 * unit;
        const VColour light(196, 196, 196, 255), dark(48, 48, 48, 255);
        ShapeBuffer frame;
        frame.add(left, top, right, bottom, light);
        frame.add(left + unit, top + unit, right, bottom, dark);
        frame.add(left + unit, top + unit, right - unit, bottom - unit,
                  VColour(0, 0, 0, 255));
        frame.draw();
    }
    if (a.item_slot >= 0)
    {
        const item_def &item = you.inv[a.item_slot];
        const int sprite = max(1, size * 3 / 4);
        const int inner = (pitch - sprite) / 2;
        if (item.base_type == OBJ_POTIONS)
        {
            const tileidx_t bottle = TILE_POTION_OFFSET + item.subtype_rnd % NDSC_POT_PRI;
            draw_tile(bottle, TEX_DEFAULT, x + inner, y + inner, sprite);
            const int badge = max(1, sprite / 2);
            draw_tile(tile, TEX_DEFAULT, x + inner + sprite - badge,
                      y + inner + sprite - badge, badge);
        }
        else
            draw_tile(tile, TEX_DEFAULT, x + inner, y + inner, sprite);
    }
    else if (tile && (a.texture != TEX_GUI || tile != TILEG_TODO))
    {
        // Main-atlas sprites need the same padding as quick bar items.
        const int sprite = a.texture == TEX_DEFAULT ? max(1, size * 3 / 4) : size;
        const int inner = (pitch - sprite) / 2;
        draw_tile(tile, a.texture, x + inner, y + inner, sprite);
    }
    if (hot)
        draw_tile(TILEI_ITEM_SLOT_SELECTED, TEX_ICONS, x, y, pitch);
}

void draw_bar()
{
    const int visible = bar_visible();
    int x = regions.left;
    const int y = regions.top;
    const int icon_size = min(bar_height - 4, icon_tile * bar_icon_percent / 100);
    for (int i = bar_offset; i < bar_offset + visible; ++i)
    {
        draw_slot(bar[i], x, y, bar_height, icon_size, gesture == QUICK_BAR && selected == i);
        x += bar_height;
    }
    draw_slot(menu_action, x, y, bar_height, icon_size, gesture == QUICK_BAR && selected == bar_menu);
    draw_slot(choices[10], x + bar_height, y, bar_height, icon_size,
              gesture == QUICK_BAR && selected == bar_keyboard);

    // A short mark on each end shows which direction still has hidden items.
    ShapeBuffer marks;
    const int mid = y + bar_height / 2;
    const VColour colour(180, 170, 142, 220);
    if (bar_offset)
        marks.add(regions.left - 3, mid - 5, regions.left - 1, mid + 5, colour);
    if (bar_offset < bar_max_offset())
        marks.add(regions.right + 1, mid - 5, regions.right + 3, mid + 5, colour);
    marks.draw();
}

void draw_wheel(FontWrapper &font)
{
    for (int i = 0; i < wheel_slots; ++i)
    {
        const double angle = i * 2 * pi / wheel_slots - pi / 2;
        const int x = center_x + lround(cos(angle) * radius);
        const int y = center_y + lround(sin(angle) * radius);
        draw_slot(choices[bindings[i]], x - slot_size / 2, y - slot_size / 2,
                  slot_size, slot_size, selected == i);
    }
    const string label = selected < 0 ? "Slide to choose"
                                     : choices[bindings[selected]].name;
    draw_text(font, label, center_x - radius, center_y - slot_size / 2,
              radius * 2, slot_size);
}
} // namespace

extern "C" JNIEXPORT void JNICALL
Java_org_develz_crawl_DcssTouch_configure(JNIEnv *env, jclass, jboolean wheel,
                                        jboolean quick_bar, jstring slots,
                                        jint wheel_size, jint bar_size)
{
    wheel_enabled = wheel;
    bar_enabled = quick_bar;
    wheel_icon_percent = max(75, min(200, (int)wheel_size));
    bar_icon_percent = max(75, min(200, (int)bar_size));
    for (int i = 0; i < wheel_slots; ++i)
        bindings[i] = default_bindings[i];
    if (slots && env->GetStringLength(slots) == wheel_slots)
    {
        const char *data = env->GetStringUTFChars(slots, nullptr);
        if (data)
        {
            for (int i = 0; i < wheel_slots; ++i)
            {
                const int value = data[i] >= 'A' ? data[i] - 'A' + 10 : data[i] - '0';
                if (value >= 0 && value < (int)ARRAYSZ(choices))
                    bindings[i] = value;
            }
            env->ReleaseStringUTFChars(slots, data);
        }
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_org_develz_crawl_DcssTouch_zoneAt(JNIEnv *, jclass, jfloat x, jfloat y)
{
    const std::lock_guard<std::mutex> lock(hit_lock);
    const int px = published.x(x);
    const int py = published.y(y);
    if (px >= skill_x && px < skill_x + skill_w
        && py >= skill_y && py < skill_y + skill_h)
    {
        return TOUCH_SKILLS;
    }
    const touch_zone zone = published.at(px, py);
    if (zone == QUICK_BAR && px >= published.key_left)
        return TOUCH_KEYS;
    return zone;
}

extern "C" JNIEXPORT void JNICALL
Java_org_develz_crawl_DcssTouch_postGesture(JNIEnv *, jclass, jint phase,
                                          jint owner, jfloat x, jfloat y)
{
    // Android delivers view positions, while Crawl lays out the SDL view
    // in scaled game pixels. Use the same frame geometry as the hit test.
    const std::lock_guard<std::mutex> lock(hit_lock);
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = (event_tag << 8) | (owner << 4) | phase;
    event.user.data1 = reinterpret_cast<void *>(static_cast<intptr_t>(published.x(x)));
    event.user.data2 = reinterpret_cast<void *>(static_cast<intptr_t>(published.y(y)));
    SDL_PushEvent(&event);
}

void mobile_skill_scroll_region(int x, int y, int w, int h)
{
    const std::lock_guard<std::mutex> lock(hit_lock);
    skill_x = x;
    skill_y = y;
    skill_w = w;
    skill_h = h;
}

int mobile_bar_height(int w, int h, int tile)
{
    if (!bar_enabled)
        return 0;
    return max(0, min(max(36, tile * bar_icon_percent / 100 + 4), min(h / 8, w / 5)));
}

void mobile_layout(int w, int h, int tile, int tab_tile, int quick_height)
{
    width = w;
    height = h;
    cell = tile;
    icon_tile = tab_tile;
    bar_height = quick_height;
    regions = hit_regions();
    regions.view_width = w;
    regions.view_height = h;
    mobile_cancel_gesture();
    publish();
}

mobile_input::mobile_input(bool enabled) : previous(waiting)
{
    waiting = enabled;
    if (enabled)
        rebuild_bar();
}

mobile_input::~mobile_input()
{
    waiting = previous;
}

bool mobile_cancel_gesture()
{
    const bool dirty = gesture != PLAYFIELD;
    gesture = PLAYFIELD;
    selected = -1;
    return dirty;
}

bool mobile_is_gesture_event(const wm_event &ev)
{
    return ev.type == WME_CUSTOMEVENT && (ev.custom.code >> 8) == event_tag;
}

bool mobile_handle_event(const wm_event &ev, int &key, bool &dirty)
{
    if (!mobile_is_gesture_event(ev))
        return false;
    if (!waiting)
        return true;
    const int phase = ev.custom.code & 0xf;
    const touch_zone owner = (touch_zone)((ev.custom.code >> 4) & 0xf);
    const int x = reinterpret_cast<intptr_t>(ev.custom.data1);
    const int y = reinterpret_cast<intptr_t>(ev.custom.data2);
    const touch_zone previous_gesture = gesture;
    const int previous_selection = selected;
    const int previous_offset = bar_offset;
    if (phase == START)
    {
        dirty = mobile_cancel_gesture();
        if (regions.at(x, y) != owner || (owner != PLAYER && owner != QUICK_BAR))
            return true;
        gesture = owner;
        origin_x = x;
        origin_y = y;
        if (owner == QUICK_BAR)
        {
            bar_start_offset = bar_offset;
            bar_drag = false;
            bar_pressed = bar_index(x, y);
        }
        if (owner == PLAYER)
        {
            const int requested = icon_tile * wheel_icon_percent / 100;
            const int limit = min(width, height - bar_height) / 3;
            radius = min(max(cell * 2, requested * 2), limit);
            slot_size = max(1, min(requested, radius * 2 / 3));
            const int margin = radius + slot_size / 2;
            center_x = max(margin, min(regions.player_x, width - margin));
            center_y = max(margin, min(regions.player_y, height - bar_height - margin));
        }
    }
    if (phase == CANCEL)
        mobile_cancel_gesture();
    else if (gesture != PLAYFIELD && gesture == owner)
    {
        if (owner == PLAYER)
            selected = wheel_index(x, y);
        else
            update_bar_drag(x, y);

        if (phase == RELEASE)
        {
            const int index = selected;
            mobile_cancel_gesture();
            if (index != -1)
            {
                const action a = owner == PLAYER ? choices[bindings[index]]
                    : index == bar_menu ? menu_action
                    : index == bar_keyboard ? choices[10] : bar[index];
                const mobile_input menu_input(false);
                key = activate(a);
            }
        }
    }
    dirty = dirty || previous_gesture != gesture || previous_selection != selected
                  || previous_offset != bar_offset;
    return true;
}

void mobile_render(bool visible, int player_x, int player_y)
{
    regions = hit_regions();
    regions.view_width = width;
    regions.view_height = height;
    if (visible && wheel_enabled)
    {
        regions.player_x = player_x;
        regions.player_y = player_y;
        regions.player_half = max(1, cell * 3 / 5);
    }
    if (visible && bar_height && !bar.empty())
    {
        const int extent = bar_height * (bar_visible() + bar_controls);
        regions.left = (width - extent) / 2;
        regions.right = regions.left + extent;
        regions.top = height - bar_height;
        regions.key_left = regions.right - bar_height;
    }
    publish();
    if (!visible)
    {
        mobile_cancel_gesture();
        return;
    }
    FontWrapper *font = tiles.get_tip_font();
    if (!font || !tiles.get_image_manager())
        return;

    glmanager->reset_transform();
    // Prime the Android GLES text pass before drawing the tile overlay.
    font->render_string(-40, -40, formatted_string(" "));
    if (regions.right > regions.left)
        draw_bar();
    if (gesture == PLAYER)
        draw_wheel(*font);
}

#endif
