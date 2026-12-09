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
#include "tilereg-cmd.h"
#include "windowmanager.h"

namespace
{

// These values match DcssTouch and the launcher's wheel action list.
enum touch_zone { PLAYFIELD, PLAYER, QUICK_BAR, KEYS };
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
};

const action choices[] = {
    { "Spells", CMD_CAST_SPELL, TILEG_CMD_CAST_SPELL, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Abilities", CMD_USE_ABILITY, TILEG_CMD_USE_ABILITY, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Items", CMD_DISPLAY_INVENTORY, TILEG_CMD_DISPLAY_INVENTORY, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Evoke", CMD_EVOKE, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Throw", CMD_FIRE_ITEM_NO_QUIVER, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Rest", CMD_REST, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Explore", CMD_EXPLORE, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Pick up", CMD_PICKUP, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Wait", CMD_WAIT, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Map", CMD_DISPLAY_MAP, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Keyboard", CMD_TOGGLE_KEYBOARD, 0, SPELL_NO_SPELL, NUM_ABILITIES },
    { "Empty", CMD_NO_CMD, 0, SPELL_NO_SPELL, NUM_ABILITIES },
};

// Layout and gesture state belong to the SDL thread. Only the published
// hit regions cross threads, and configuration is set before SDL starts.
struct hit_regions
{
    int player_x = -1, player_y = -1, player_half = 0;
    int width = 0, top = 0, height = 0, key_width = 0;

    touch_zone at(int x, int y) const
    {
        if (x >= 0 && x < width && y >= top && y < height)
            return x >= width - key_width ? KEYS : QUICK_BAR;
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
hit_regions regions;
bool waiting = false;
bool wheel_enabled = true, bar_enabled = true;
int bindings[wheel_slots] = { 0, 1, 2, 3, 4, 5, 6, 7 };
int width = 0, height = 0, cell = 32, bar_width = 0, bar_height = 0;
int origin_x = 0, origin_y = 0, center_x = 0, center_y = 0;
int radius = 0, slot_size = 0;
int selected = -1;
touch_zone gesture = PLAYFIELD;
vector<action> bar;

void publish()
{
    const std::lock_guard<std::mutex> lock(hit_lock);
    published = waiting ? regions : hit_regions();
}

void rebuild_bar()
{
    bar.clear();
    if (!bar_height)
        return;

    // Give the fixed commands and keyboard room before adding hot spells
    // and abilities. Every rendered button fits and can be reached.
    const int slots = max(4, min(10, bar_width / bar_height));
    bar.reserve(slots - 1);
    bar.push_back(choices[6]);
    bar.push_back(choices[5]);
    bar.push_back(choices[7]);
    const int dynamic_slots = slots - 4;
    int spells = 0;
    for (int i = 0; i < 52 && spells < min(4, dynamic_slots); ++i)
    {
        const spell_type spell = get_spell_by_letter(index_to_letter(i));
        if (spell == SPELL_NO_SPELL)
            continue;
        bar.push_back({ spell_title(spell), CMD_CAST_SPELL, tileidx_spell(spell),
                        spell, NUM_ABILITIES });
        ++spells;
    }
    if ((int)bar.size() < slots - 1)
    {
        for (const talent &tal : your_talents())
        {
            if (tal.which == ABIL_RENOUNCE_RELIGION)
                continue;
            bar.push_back({ ability_name(tal.which), CMD_USE_ABILITY,
                            tileidx_ability(tal.which), SPELL_NO_SPELL, tal.which });
            if ((int)bar.size() == slots - 1)
                break;
        }
    }
}

int bar_index(int x, int y)
{
    if (regions.at(x, y) != QUICK_BAR || bar.empty())
        return -1;
    return x * bar.size() / (bar_width - regions.key_width);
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

void draw_slot(FontWrapper &font, const action &a, int x, int y,
               int w, int h, bool hot)
{
    if (a.cmd == CMD_NO_CMD)
        return;
    ShapeBuffer background;
    background.add(x + 1, y + 1, x + w - 1, y + h - 1,
                   hot ? VColour(126, 101, 50, 245) : VColour(23, 26, 31, 225));
    background.draw();
    tileidx_t tile = a.tile ? a.tile : tileidx_command(a.cmd);
    if (tile && tile != TILEG_TODO)
    {
        const int size = min(w, h) * 4 / 5;
        draw_tile(tile, TEX_GUI, x + (w - size) / 2, y + (h - size) / 2, size);
    }
    else
        draw_text(font, a.name, x, y, w, h);
}

void draw_bar(FontWrapper &font)
{
    if (bar.empty())
        return;
    const int usable = bar_width - regions.key_width;
    const int y = height - bar_height;
    for (int i = 0, n = bar.size(); i < n; ++i)
    {
        const int x = (i * usable + n - 1) / n;
        const int end = ((i + 1) * usable + n - 1) / n;
        draw_slot(font, bar[i], x, y, end - x, bar_height,
                  gesture == QUICK_BAR && selected == i);
    }
    // Keep the keyboard discoverable even when a physical keyboard is absent.
    action keys = choices[10];
    keys.name = "Keys";
    draw_slot(font, keys, usable, y, regions.key_width, bar_height, false);
}

void draw_wheel(FontWrapper &font)
{
    for (int i = 0; i < wheel_slots; ++i)
    {
        const double angle = i * 2 * pi / wheel_slots - pi / 2;
        const int x = center_x + lround(cos(angle) * radius);
        const int y = center_y + lround(sin(angle) * radius);
        draw_slot(font, choices[bindings[i]], x - slot_size / 2, y - slot_size / 2,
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
                                        jboolean quick_bar, jstring slots)
{
    wheel_enabled = wheel;
    bar_enabled = quick_bar;
    for (int i = 0; i < wheel_slots; ++i)
        bindings[i] = i;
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
    return published.at(x, y);
}

extern "C" JNIEXPORT void JNICALL
Java_org_develz_crawl_DcssTouch_postGesture(JNIEnv *, jclass, jint phase,
                                          jint owner, jfloat x, jfloat y)
{
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = (event_tag << 8) | (owner << 4) | phase;
    event.user.data1 = reinterpret_cast<void *>(static_cast<intptr_t>(x));
    event.user.data2 = reinterpret_cast<void *>(static_cast<intptr_t>(y));
    SDL_PushEvent(&event);
}

int mobile_bar_height(int w, int h, int tile)
{
    if (!bar_enabled)
        return 0;
    return max(0, min(min(tile * 3 / 2, h / 8), w / 5));
}

void mobile_layout(int w, int h, int tile, int quick_width, int quick_height)
{
    width = w;
    height = h;
    cell = tile;
    bar_width = quick_width;
    bar_height = quick_height;
    regions = hit_regions();
    mobile_cancel_gesture();
    publish();
}

mobile_input::mobile_input(bool enabled) : previous(waiting)
{
    waiting = enabled;
    if (enabled)
        rebuild_bar();
    publish();
}

mobile_input::~mobile_input()
{
    waiting = previous;
    publish();
}

bool mobile_cancel_gesture()
{
    const bool dirty = gesture != PLAYFIELD;
    gesture = PLAYFIELD;
    selected = -1;
    return dirty;
}

bool mobile_handle_event(const wm_event &ev, int &key, bool &dirty)
{
    if (ev.type != WME_CUSTOMEVENT || (ev.custom.code >> 8) != event_tag)
        return false;
    if (!waiting)
        return true;
    const int phase = ev.custom.code & 0xf;
    const touch_zone owner = (touch_zone)((ev.custom.code >> 4) & 0xf);
    const int x = reinterpret_cast<intptr_t>(ev.custom.data1);
    const int y = reinterpret_cast<intptr_t>(ev.custom.data2);
    const touch_zone previous_gesture = gesture;
    const int previous_selection = selected;
    if (phase == START)
    {
        dirty = mobile_cancel_gesture();
        if (regions.at(x, y) != owner || (owner != PLAYER && owner != QUICK_BAR))
            return true;
        gesture = owner;
        origin_x = x;
        origin_y = y;
        if (owner == PLAYER)
        {
            radius = min(cell * 3, min(width, height - bar_height) / 3);
            slot_size = max(1, radius * 3 / 5);
            const int margin = radius + slot_size / 2;
            center_x = max(margin, min(regions.player_x, width - margin));
            center_y = max(margin, min(regions.player_y, height - bar_height - margin));
        }
    }
    if (phase == CANCEL)
        mobile_cancel_gesture();
    else if (gesture != PLAYFIELD && gesture == owner)
    {
        selected = owner == PLAYER ? wheel_index(x, y) : bar_index(x, y);
        if (phase == RELEASE)
        {
            const int index = selected;
            mobile_cancel_gesture();
            if (index >= 0)
            {
                const action a = owner == PLAYER ? choices[bindings[index]] : bar[index];
                const mobile_input menu_input(false);
                key = activate(a);
            }
        }
    }
    dirty = dirty || previous_gesture != gesture || previous_selection != selected;
    return true;
}

void mobile_render(bool visible, int player_x, int player_y)
{
    regions = hit_regions();
    if (visible && wheel_enabled)
    {
        regions.player_x = player_x;
        regions.player_y = player_y;
        regions.player_half = max(1, cell * 3 / 5);
    }
    if (visible && bar_height && !bar.empty())
    {
        regions.width = bar_width;
        regions.top = height - bar_height;
        regions.height = height;
        regions.key_width = max(bar_height, bar_width / 11);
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
    if (regions.width)
        draw_bar(*font);
    if (gesture == PLAYER)
        draw_wheel(*font);
}

#endif
