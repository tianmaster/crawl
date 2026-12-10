/**
 * @file
 * @brief Skill menu.
**/

// this precompiled header must be the first include otherwise
// includes before it will be ignored without any warning in MSVC
#include "AppHdr.h"

#include <cmath>
#include <clocale>

#include "skill-menu.h"

#include "artefact.h"
#include "art-enum.h"
#include "cio.h"
#include "clua.h"
#include "command.h"
#include "describe.h"
#include "english.h" // apostrophise
#include "evoke.h"
#include "god-passive.h" // passive_t::bondage_skill_boost
#include "hints.h"
#include "options.h"
#ifdef __ANDROID__
#include "outer-menu.h"
#include "tiles_mobile.h"
#include "windowmanager.h"
#endif
#include "output.h"
#include "religion.h"
#include "state.h"
#include "stringutil.h"
#include "tilefont.h"
#ifdef USE_TILE
 #include "tilepick.h"
 #include "tilereg-crt.h"
#endif
#include "ui.h"
#include "ui-narrow.h"
#include "unwind.h"

using namespace ui;

menu_letter2 SkillMenuEntry::m_letter;
SkillMenu skm;

static string _format_skill_target(int target);

#ifdef USE_TILE_LOCAL
bool SkillTextTileItem::handle_mouse(const wm_mouse_event& me)
{
    if (me.event == wm_mouse_event::PRESS
        && (me.button == wm_mouse_event::LEFT && me.mod & TILES_MOD_SHIFT))
    {
        skill_type sk = skill_type(get_id());
        if (is_invalid_skill(sk))
            return false;

        skm.select(sk, 'A');
        return true;
    }
    else if (me.event == wm_mouse_event::PRESS
        && me.button == wm_mouse_event::RIGHT)
    {
        skill_type sk = skill_type(get_id());
        if (is_invalid_skill(sk))
            return false;
        describe_skill(sk);
        return true;
    }
    else
        return false;
}
#endif

// One skill row looks like:
//
//     " a + Fighting     14.2  45% +3"
//      ^^^^ ^^^^^^^^^^^^ ^^^^ ^^^^ ^^^
//      |    |            |    |    +-- aptitude column
//      |    |            |    +------- view column (training %, target, ...)
//      |    |            +------------ level column
//      |    +------------------------- name column
//      +------------------------------ hotkey and training sign
//
// All of these are in character cells. MenuFreeform puts one empty cell
// between items, so an item needs `cells + 1` of horizontal space.
static const int SK_PREFIX_CELLS = 4;   // " a +"
static const int SK_LEVEL_CELLS  = 4;   // "27.0"
static const int SK_PROGRESS_CELLS = 6; // "> 27.0"
static const int SK_APT_CELLS    = 3;   // "+4 "
static const int SK_MAX_COLS     = 80;  // never get wider than the old layout
static const int SK_MIN_COLS     = 30;  // two columns of the most compact tier

SkillMenuEntry::SkillMenuEntry(coord_def coord)
{
#ifdef USE_TILE_LOCAL
    m_name = new SkillTextTileItem();
#else
    m_name = new TextItem();
#endif

    m_level = new NoSelectTextItem();
    m_progress = new EditableTextItem();
    m_progress->set_editable(false);
    m_aptitude = new FormattedTextItem();
    m_aptitude->allow_highlight(false);

#ifdef USE_TILE_LOCAL
    const int height = skm.get_line_height();
    m_name->set_height(height);
    if (is_set(SKMF_SKILL_ICONS))
    {
        m_level->set_height(height);
        m_progress->set_height(height);
        m_aptitude->set_height(height);
    }
#endif

    skm.add_item(m_name, skm.name_size(), coord, false);
    m_name->set_highlight_colour(RED);
    skm.add_item(m_level, skm.level_size(), coord, false);
    skm.add_item(m_progress, skm.progress_size(), coord, false);
    skm.add_item(m_aptitude, skm.apt_size(), coord, false);

    // Columns that don't fit on this screen are hidden entirely rather than
    // being drawn off the edge of the menu.
    if (!skm.level_size())
        m_level->set_visible(false);
    if (!skm.progress_size())
        m_progress->set_visible(false);
    if (!skm.apt_size())
        m_aptitude->set_visible(false);
}

// Public methods
int SkillMenuEntry::get_id()
{
    return m_name->get_id();
}

TextItem* SkillMenuEntry::get_name_item() const
{
    return m_name;
}

skill_type SkillMenuEntry::get_skill() const
{
    return m_sk;
}

static skill_set _shown_skills(skill_menu_state state)
{
    skill_set shown;
    switch (state)
    {
    case SKM_SHOW_DEFAULT:
        shown = default_shown_skills();
        break;
    case SKM_SHOW_ALL:
        for (skill_type sk = SK_FIRST_SKILL; sk < NUM_SKILLS; ++sk)
            if (!is_useless_skill(sk, false))
                shown.insert(sk);
        break;
    default:
        break;
    }
    return shown;
}

bool SkillMenuEntry::is_selectable(bool)
{
    if (is_invalid_skill(m_sk))
        return false;

    if (is_useless_skill(m_sk))
        return false;

    if (is_set(SKMF_HELP))
        return true;

    if (you.has_mutation(MUT_DISTRIBUTED_TRAINING))
        return false;

    if (mastered())
        return false;

    // if it's visible at this point, it's selectable.
    return true;
}

bool SkillMenuEntry::is_set(int flag) const
{
    return skm.is_set(flag);
}

bool SkillMenuEntry::mastered() const
{
    return (is_set(SKMF_EXPERIENCE) ? skm.get_raw_skill_level(m_sk)
                                    : you.skills[m_sk]) >= MAX_SKILL_LEVEL;
}

void SkillMenuEntry::refresh(bool keep_hotkey)
{
    if (m_sk == SK_TITLE)
        set_title();
    else if (is_invalid_skill(m_sk) || is_useless_skill(m_sk, false))
        _clear();
    else
    {
        set_name(keep_hotkey);
        set_display();
        if (is_set(SKMF_APTITUDE))
            set_aptitude();
    }
}

void SkillMenuEntry::set_display()
{
    if (m_sk == SK_TITLE)
        set_title();

    if (is_invalid_skill(m_sk))
        return;

    switch (skm.get_state(SKM_VIEW))
    {
    case SKM_VIEW_TRAINING:  set_training();         break;
    case SKM_VIEW_COST:      set_cost();             break;
    case SKM_VIEW_TARGETS:   set_targets();          break;
    case SKM_VIEW_PROGRESS:  set_progress();         break;
    case SKM_VIEW_NEW_LEVEL: set_new_level();        break;
    case SKM_VIEW_POINTS:    set_points();           break;
    default: die("Invalid view state.");
    }
}

void SkillMenuEntry::set_name(bool keep_hotkey)
{
    if (is_invalid_skill(m_sk))
        return;

    if (!keep_hotkey)
        m_name->clear_hotkeys();

    if (is_selectable(keep_hotkey))
    {
        if (!keep_hotkey)
        {
            m_name->add_hotkey(++m_letter);
            m_name->add_hotkey(toupper_safe(m_letter));
        }
        m_name->set_id(m_sk);
        m_name->allow_highlight(true);
    }
    else
    {
        m_name->set_id(-1);
        m_name->allow_highlight(false);
    }

    // No padding: the name item is clipped to its own width, and padding in a
    // narrow layout would only push the text out of view.
    m_name->set_text(make_stringf("%s %s", get_prefix().c_str(),
                                  skill_name(m_sk)));
    m_name->set_fg_colour(get_colour());
#ifdef USE_TILE_LOCAL
    if (is_set(SKMF_SKILL_ICONS))
    {
        m_name->clear_tile();
        if (you.skills[m_sk] >= MAX_SKILL_LEVEL)
            m_name->add_tile(tile_def(tileidx_skill(m_sk, TRAINING_MASTERED)));
        else if (you.training[m_sk] == TRAINING_DISABLED)
            m_name->add_tile(tile_def(tileidx_skill(m_sk, TRAINING_INACTIVE)));
        else
            m_name->add_tile(tile_def(tileidx_skill(m_sk, you.train[m_sk])));
    }
#endif
    set_level();
}

void SkillMenuEntry::set_skill(skill_type sk)
{
    m_sk = sk;
    refresh(false);
}

// Private Methods
void SkillMenuEntry::_clear()
{
    m_sk = SK_NONE;

    m_name->set_text("");
    m_level->set_text("");
    m_progress->set_text("");
    m_aptitude->set_text("");

    m_name->set_id(-1);
    m_name->clear_hotkeys();
    m_name->allow_highlight(false);
#ifdef USE_TILE_LOCAL
    if (is_set(SKMF_SKILL_ICONS))
        m_name->clear_tile();
#endif
}
static COLOURS _skill_level_colour(skill_type skill, bool adjusted, bool help,
                                   bool mastered)
{
    // Skills being actively trained may get further distinction.
    bool use_bright_colour = you.train[skill] == TRAINING_ENABLED
        || you.train[skill] == TRAINING_FOCUSED;

    if (help)
        return LIGHTGRAY;
    else if (adjusted
             && you.skill(skill, 10, true) != you.skill(skill, 10, false))
    {
        if (you.skill(skill, 10, true) < you.skill(skill, 10, false))
            return use_bright_colour ? LIGHTGREEN : GREEN;
        else
            return use_bright_colour ? LIGHTMAGENTA : MAGENTA;
    }
    else if (mastered)
        return YELLOW;
    else if (!you.training[skill])
        return DARKGREY;
    else if (you.skill_manual_points[skill])
        return LIGHTBLUE;
    else if (you.train[skill] == TRAINING_FOCUSED)
        return WHITE;
    else
        return LIGHTGREY;
}

COLOURS SkillMenuEntry::get_colour() const
{
    return _skill_level_colour(m_sk, skm.get_state(SKM_LEVEL) == SKM_LEVEL_ENHANCED,
                               is_set(SKMF_HELP), mastered());
}

string SkillMenuEntry::get_prefix()
{
    int letter;
    const vector<int> hotkeys = m_name->get_hotkeys();

    if (!hotkeys.empty())
        letter = hotkeys[0];
    else
        letter = ' ';

    const int sign = (is_useless_skill(m_sk) || mastered()) ? ' ' :
                                   (you.train[m_sk] == TRAINING_FOCUSED) ? '*' :
                                          you.train[m_sk] ? '+'
                                                          : '-';
    // Keep the prefix in line with the room the layout gave it: on a narrow
    // column " a + " would eat most of the cells the name needs.
    switch (skm.prefix_cells())
    {
    case 5:  return make_stringf(" %c %c", letter, sign);
    case 3:  return make_stringf("%c%c", letter, sign);
    default: return make_stringf("%c", sign);
    }
}

void SkillMenuEntry::set_aptitude()
{
    string text = "<white>";

    const bool manual = you.skill_manual_points[m_sk] > 0;
    const int apt = species_apt(m_sk, you.species);

    if (apt != 0)
        text += make_stringf("%+d", apt);
    else
        text += make_stringf(" %d", apt);

    text += "</white>";
    if (apt < 10 && apt > -10)
        text += " ";

    if (manual)
    {
        skm.set_flag(SKMF_MANUAL);
        text += "<lightred>+4</lightred>";
    }

    m_aptitude->set_text(text);
}

void SkillMenuEntry::set_level()
{
    int level;
    const bool real = skm.get_state(SKM_LEVEL) != SKM_LEVEL_ENHANCED;

    if (is_set(SKMF_EXPERIENCE))
        level = skm.get_saved_skill_level(m_sk, real);
    else
        level = you.skill(m_sk, 10, real);

    if (mastered())
        m_level->set_text(to_string(level / 10));
    else
        m_level->set_text(make_stringf("%4.1f", level / 10.0));
    m_level->set_fg_colour(get_colour());
}

void SkillMenuEntry::set_new_level()
{
    m_progress->set_editable(false);

    const bool real = skm.get_state(SKM_LEVEL) != SKM_LEVEL_ENHANCED;
    int new_level = 0;
    if (is_set(SKMF_EXPERIENCE) && is_selectable())
    {
        new_level = you.skill(m_sk, 10, real);
        m_progress->set_fg_colour(CYAN);
        if (you.training[m_sk])
            m_progress->set_text(make_stringf("> %4.1f", new_level / 10.0));
        else
            m_progress->set_text(string(skm.progress_size(), ' '));
        return;
    }

    if (is_selectable())
        m_progress->set_text(make_stringf("> %4.1f", new_level / 10.0));
    else
        m_progress->set_text("");

}

void SkillMenuEntry::set_points()
{
    m_progress->set_text(make_stringf("%5d", you.skill_points[m_sk]));
    m_progress->set_fg_colour(LIGHTGREY);
    m_progress->set_editable(false);
}

void SkillMenuEntry::set_progress()
{
    if (mastered())
        m_progress->set_text("");
    else
    {
        m_progress->set_text(make_stringf(" %2d%%",
                                          get_skill_percentage(m_sk)));
    }
    m_progress->set_fg_colour(CYAN);
    m_progress->set_editable(false);
}

EditableTextItem *SkillMenuEntry::get_progress()
{
    return m_progress;
}

// Whether to display the base target or the modified one.
static bool _visible_skill_target_is_base(skill_type sk, bool base)
{
    // If the skill isn't actually modified, show whatever target exists.
    if (!you.get_training_target(sk, base)
        && you.get_training_target(sk, !base)
        && you.skill(sk, 10, true, false) == you.skill(sk, 10, false, false))
    {
        return !base;
    }
    return base;
}

static bool _shown_target_is_base(skill_type sk)
{
    return _visible_skill_target_is_base(sk, skm.get_state(SKM_LEVEL) == SKM_LEVEL_NORMAL);
}

void SkillMenuEntry::set_targets()
{
    const bool base = _shown_target_is_base(m_sk);
    int target = you.get_training_target(m_sk, base);
    if (target == 0)
    {
        m_progress->set_text("--");
        m_progress->set_fg_colour(DARKGREY);
    }
    else
    {
        m_progress->set_text(_format_skill_target(target));
        if (target_met(m_sk, base))
            m_progress->set_fg_colour(DARKGREY); // mainly comes up in wizmode
        else
            m_progress->set_fg_colour(get_colour());
    }
    m_progress->set_editable(true, 4);
}

void SkillMenuEntry::set_title()
{
    m_name->allow_highlight(false);
    m_name->set_text(skm.name_size() >= 15 ? "     Skill" : "Skill");
    m_level->set_text("Level");

    m_name->set_fg_colour(BLUE);
    m_level->set_fg_colour(BLUE);
    m_progress->set_fg_colour(BLUE);

    if (is_set(SKMF_APTITUDE))
        m_aptitude->set_text("<blue>Apt </blue>");

    // These are shortened where the column is too narrow for the full word.
    switch (skm.get_state(SKM_VIEW))
    {
    case SKM_VIEW_TRAINING:  m_progress->set_text("Train"); break;
    case SKM_VIEW_TARGETS:   m_progress->set_text("Target"); break;
    case SKM_VIEW_PROGRESS:  m_progress->set_text("Progr"); break;
    case SKM_VIEW_POINTS:    m_progress->set_text("Points"); break;
    case SKM_VIEW_COST:      m_progress->set_text("Cost");  break;
    case SKM_VIEW_NEW_LEVEL: m_progress->set_text("> New"); break;
    default: die("Invalid view state.");
    }
}

void SkillMenuEntry::set_training()
{
    m_progress->set_editable(false);

    if (!you.training[m_sk])
        m_progress->set_text("");
    else
        m_progress->set_text(make_stringf("%2d%%", you.training[m_sk]));
    m_progress->set_fg_colour(BROWN);
}

void SkillMenuEntry::set_cost()
{
    m_progress->set_editable(false);

    if (you.skills[m_sk] == MAX_SKILL_LEVEL)
        return;
    if (you.skill_manual_points[m_sk])
        m_progress->set_fg_colour(LIGHTRED);
    else
        m_progress->set_fg_colour(CYAN);

    auto ratio = scaled_skill_cost(m_sk);
    // Don't let the displayed number go greater than 4 characters
    if (ratio > 0)
        m_progress->set_text(make_stringf("%4.*f", ratio < 100 ? 1 : 0, ratio));
}

SkillMenuSwitch::SkillMenuSwitch(string name, int hotkey) : m_name(name)
{
    add_hotkey(hotkey);
    set_highlight_colour(YELLOW);
}

void SkillMenuSwitch::add(skill_menu_state state)
{
    m_states.push_back(state);
    if (m_states.size() == 1)
        m_state = state;
}
skill_menu_state SkillMenuSwitch::get_state()
{
    return m_state;
}

static bool _any_crosstrained()
{
    for (skill_type sk = SK_FIRST_SKILL; sk < NUM_SKILLS; ++sk)
    {
        // Assumes crosstraining is symmetric; otherwise we should
        // iterate over the result of get_crosstrain_skills and
        // check the levels of *those* skills
        if (you.skill_points[sk]
            && !get_crosstrain_skills(sk).empty())
        {
            // Didn't necessarily boost us by a noticeable amount,
            // but close enough.
            return true;
        }
    }
    return false;
}

static bool _charlatan_bonus()
{
    if (you.unrand_equipped(UNRAND_CHARLATANS_ORB)
        && you.skill(SK_EVOCATIONS, 10, true) > 0)
    {
        return true;
    }
    return false;
}

static bool _hermit_bonus()
{
    if (you.unrand_equipped(UNRAND_HERMITS_PENDANT)
        && you.skill(SK_INVOCATIONS, 10,  true) < 140)
    {
        return true;
    }
    return false;
}

static bool _hermit_penalty()
{
    if (you.unrand_equipped(UNRAND_HERMITS_PENDANT))
    {
        if (you.skill(SK_EVOCATIONS, 10, true) > 0
            || you.skill(SK_INVOCATIONS, 10, true) > 140)
        return true;
    }
    return false;
}

static bool _wildshape_bonus()
{
    if (you.skill(SK_SHAPESHIFTING, 10, true) > 0
        && you.wearing_jewellery(AMU_WILDSHAPE))
    {
        return true;
    }
    return false;
}

string SkillMenuSwitch::get_help()
{
    switch (m_state)
    {
    case SKM_MODE_AUTO:
        return "In automatic mode, skills are trained as you use them.";
    case SKM_MODE_MANUAL:
        return "In manual mode, experience is spread evenly across all "
                "activated skills.";
    case SKM_DO_PRACTISE:
        if (skm.is_set(SKMF_SIMPLE))
            return hints_skills_info();
        else
            return "Press the letter of a skill to choose whether you want to "
                   "practise it. Skills marked with '<darkgrey>-</darkgrey>' "
                   "will not be trained.";
    case SKM_DO_FOCUS:
        return "Press the letter of a skill to cycle between "
               "<darkgrey>disabled</darkgrey> (<darkgrey>-</darkgrey>), "
               "enabled (+) and <white>focused</white> (<white>*</white>). "
               "Focused skills train twice as fast relative to others.";
    case SKM_LEVEL_ENHANCED:
    {
        string result;
        if (skm.is_set(SKMF_ENHANCED))
        {
            vector<string> causes;
            if (you.duration[DUR_HEROISM])
                causes.push_back("Heroism");

            if (!you.skill_boost.empty()
                && have_passive(passive_t::bondage_skill_boost))
            {
                causes.push_back(apostrophise(god_name(you.religion))
                                 + " power");
            }
            if (_any_crosstrained())
                causes.push_back("cross-training");
            if (_hermit_bonus())
                causes.push_back("the Hermit's pendant");
            if (_wildshape_bonus())
                causes.push_back("wildshape");
            if (_charlatan_bonus())
                causes.push_back("the Charlatan's Orb");
            if (you.form == transformation::walking_scroll)
                causes.push_back("scribal knowledge");
            if (you.form == transformation::jademantle)
                causes.push_back("jademantle form");
            result = "Skills enhanced by "
                     + comma_separated_line(causes.begin(), causes.end())
                     + " are in <green>green</green>.";
        }

        if (skm.is_set(SKMF_REDUCED))
        {
            vector<const char *> causes;
            if (player_under_penance(GOD_ASHENZARI))
                causes.push_back("Ashenzari's anger");
            if (_hermit_penalty())
                causes.push_back("the Hermit's pendant");
            if (you.has_bane(BANE_DILETTANTE))
                causes.push_back("the Bane of the Dilettante");
            if (you.form == transformation::jademantle)
                causes.push_back("jademantle form");
            if (!result.empty())
                result += " ";
            result += "Skills reduced by "
                      + comma_separated_line(causes.begin(), causes.end())
                      + " are in <magenta>magenta</magenta>.";
        }

        if (!result.empty())
            return result;
    }
    case SKM_VIEW_TRAINING:
        if (skm.is_set(SKMF_SIMPLE))
            return hints_skill_training_info();
        else
            return "The percentage of incoming experience used"
                   " to train each skill is in <brown>brown</brown>.\n";
    case SKM_VIEW_TARGETS:
        if (skm.is_set(SKMF_SIMPLE))
            return hints_skill_targets_info();
        else
            return "The current training targets, if any.\n";
    case SKM_VIEW_PROGRESS:
        return "The percentage of the progress done before reaching next "
               "level is in <cyan>cyan</cyan>.\n";
    case SKM_VIEW_COST:
    {
        if (skm.is_set(SKMF_SIMPLE))
            return hints_skill_costs_info();

        string result =
               "The relative cost of raising each skill is in "
               "<cyan>cyan</cyan>";
        if (skm.is_set(SKMF_MANUAL))
        {
            result += " (or <lightred>red</lightred> if enhanced by a "
                      "manual)";
        }
        result += ".\n";
        return result;
    }
    default: return "";
    }
}

string SkillMenuSwitch::get_name(skill_menu_state state)
{
    switch (state)
    {
    case SKM_MODE_AUTO:      return "auto";
    case SKM_MODE_MANUAL:    return "manual";
    case SKM_DO_PRACTISE:    return "train";
    case SKM_DO_FOCUS:       return "focus";
    case SKM_SHOW_DEFAULT:   return "useful";
    case SKM_SHOW_ALL:       return "all";
    case SKM_LEVEL_ENHANCED:
        return (skm.is_set(SKMF_ENHANCED)
                && skm.is_set(SKMF_REDUCED)) ? "modified" :
                   skm.is_set(SKMF_ENHANCED) ? "enhanced"
                                             : "reduced";
    case SKM_LEVEL_NORMAL:   return "base";
    case SKM_VIEW_TRAINING:  return "training";
    case SKM_VIEW_TARGETS:   return "targets";
    case SKM_VIEW_PROGRESS:  return "progress";
    case SKM_VIEW_POINTS:    return "points";
    case SKM_VIEW_NEW_LEVEL: return "new level";
    case SKM_VIEW_COST:      return "cost";
    default: die ("Invalid switch state.");
    }
}

void SkillMenuSwitch::set_state(skill_menu_state state)
{
    // We only set it if it's a valid state.
    for (auto candidate : m_states)
    {
        if (candidate == state)
        {
            m_state = state;
            return;
        }
    }
}

int SkillMenuSwitch::size() const
{
    if (m_states.size() <= 1)
        return 0;
    else
        return formatted_string::parse_string(m_text).width();
}

bool SkillMenuSwitch::toggle()
{
    if (m_states.size() <= 1)
        return false;

    auto it = find(begin(m_states), end(m_states), m_state);
    ASSERT(it != m_states.end());
    ++it;
    if (it == m_states.end())
        it = m_states.begin();

    m_state = *it;
    update();
    return true;
}

void SkillMenuSwitch::update()
{
    if (m_states.size() <= 1)
    {
        set_text("");
        return;
    }

    const vector<int> hotkeys = get_hotkeys();
    ASSERT(hotkeys.size());
    string text = make_stringf(" [<yellow>%c</yellow>] ", hotkeys[0]);
    for (auto it = m_states.begin(); it != m_states.end(); ++it)
    {
        if (it != m_states.begin())
            text += '|';

        const string col = (*it == m_state) ? "white" : "darkgrey";
        text += make_stringf("<%s>%s</%s>", col.c_str(), get_name(*it).c_str(),
                             col.c_str());
    }
    if (m_name.empty())
        text += "  ";
    else
        text += make_stringf(" %s  ", m_name.c_str());
    set_text(text);
}

SkillMenu::SkillMenu() : PrecisionMenu(), m_ff(nullptr), m_highlighter(nullptr),
                         m_flags(0), m_min_coord(), m_max_coord(), m_pos(),
#ifdef USE_TILE_LOCAL
                         line_height(1),
#endif
                         m_cols(SK_MAX_COLS),
                         m_name_size(5 + 15), m_level_size(SK_LEVEL_CELLS + 1),
                         m_progress_size(SK_PROGRESS_CELLS),
                         m_apt_size(SK_APT_CELLS + 1),
                         m_prefix_cells(5),
                         m_col_split(38), m_compact_buttons(false),
                         m_title(nullptr), m_help(nullptr),
                         m_help_button(nullptr), m_middle_button(nullptr),
                         m_clear_targets_button(nullptr)
{
}

void SkillMenu::init_experience()
{
    if (is_set(SKMF_EXPERIENCE) && !m_skill_backup.state_saved())
    {
        m_skill_backup.save();
        if (you.auto_training)
            for (int i = 0; i < NUM_SKILLS; ++i)
            {
                // only enable currently autotraining skills, not all skills
                const skill_type sk = skill_type(i);
                if (!you.training[sk])
                    you.train[sk] = TRAINING_DISABLED;
            }
        you.auto_training = false;
        reset_training();
        you.clear_all_training_targets();
    }
}

/**
 * resolve the player's experience state at the end of the skill menu, dealing
 * with any experience applied to this skill menu instance (e.g. by a potion
 * of experience).
 *
 * @param experience_change whether to actually do the experience change, or
 *                          just do cleanup.
 */
void SkillMenu::finish_experience(bool experience_change)
{
    if (is_set(SKMF_EXPERIENCE) && m_skill_backup.state_saved())
    {
        if (experience_change)
        {
            redraw_screen();
            update_screen();
            unwind_bool change_xp_for_real(crawl_state.simulating_xp_gain, false);
            train_skills();
        }
        m_skill_backup.restore_training();
        m_skill_backup = skill_state();
    }
}

namespace
{

// One way of fitting a skill row into a given number of columns. Rows are
// listed from richest to poorest; init() takes the first one that fits.
struct skill_col_tier
{
    int name;       // cells for the skill name
    bool level;     // show the level column at all?
    bool progress;  // show the view column (training %, target, cost, ...)?
    bool apt;       // show the species aptitude?
};

// We drop the columns in order of how easily the player can live without them:
// aptitude is repeated in the skill description, the view column can be
// cycled through on a wider screen, and the name is the last thing to go.
//
// Everything from `{ 4, true, ... }` downwards only fits two columns on a
// phone with a large font, where there is no room left for the level column.
// Losing the numbers still beats losing half the skills.
static const skill_col_tier SK_COL_TIERS[] =
{
    { 15, true,  true,  true  },
    { 15, true,  true,  false },
    { 15, true,  false, false },
    { 12, true,  false, false },
    { 10, true,  false, false },
    {  8, true,  false, false },
    {  6, true,  false, false },
    {  4, true,  false, false },
    { 14, false, false, false },
    { 12, false, false, false },
    { 10, false, false, false },
    {  8, false, false, false },
    {  6, false, false, false },
    {  4, false, false, false },
    {  2, false, false, false },
};

/**
 * Cells the hotkey/training-sign prefix needs for a name column of
 * @p name_cells. The prefix shrinks before the name does: on a narrow column
 * four cells of " a + " would leave almost nothing for the name itself.
 */
int _prefix_cells(int name_cells)
{
    if (name_cells >= 14)
        return 5;   // " a + " + separator
    if (name_cells >= 8)
        return 3;   // "a+" + separator
    return 2;       // training sign only + separator
}

// Width of one entry (both columns of it, i.e. name..aptitude) in cells.
int _tier_width(const skill_col_tier &tier, bool icons)
{
    int width = _prefix_cells(tier.name) + tier.name + (icons ? 4 : 0);
    int shown = 1;
    if (tier.level)
    {
        width += SK_LEVEL_CELLS + 1;
        ++shown;
    }
    if (tier.progress)
    {
        width += SK_PROGRESS_CELLS + 1;
        ++shown;
    }
    if (tier.apt)
    {
        width += SK_APT_CELLS + 1;
        ++shown;
    }
    return width + (shown - 1);
}

const skill_col_tier *_pick_tier(int cols, bool icons)
{
    for (const auto &tier : SK_COL_TIERS)
        if (2 * _tier_width(tier, icons) <= cols)
            return &tier;

    return &SK_COL_TIERS[ARRAYSZ(SK_COL_TIERS) - 1];
}

// Skill icons cost four cells per column; only use them when the name still
// gets a usable amount of room afterwards.
bool _icons_fit(int cols)
{
#ifdef USE_TILE_LOCAL
    if (!Options.tile_menu_icons)
        return false;

    const skill_col_tier &tier = *_pick_tier(cols, true);
    return tier.name >= 8 && 2 * _tier_width(tier, true) <= cols;
#else
    return false;
#endif
}

// Width in cells that the whole menu uses on a screen of `screen_cols` cells.
int _menu_width_cells(int screen_cols)
{
    const int cols = min(SK_MAX_COLS, max(1, screen_cols));
    const bool icons = _icons_fit(cols);
    return 2 * _tier_width(*_pick_tier(cols, icons), icons);
}

// How many cells the three legend buttons need, in total.
int _button_row_width(bool compact)
{
    const int help_w = compact ? 8 : 23;
    const int mid_w = compact ? 11 : 24;
    const int clear_w = compact ? 10 : 25;
    return help_w + mid_w + clear_w + 2; // one cell between the buttons
}

} // namespace

/**
 * Lay the menu out for the space that is actually available.
 *
 * @param flag          SKMF_* flags for this menu.
 * @param region_height Height of the region, for the pre-layout call that
 *                      happens before a region has been assigned.
 */
void SkillMenu::init(int flag, int region_height)
{
#ifdef USE_TILE_LOCAL
    FontWrapper *font = tiles.get_crt_font();
    const int char_h = font ? (int)font->char_height() : 1;
    const int width = tiles.get_window_size().x > 0 ? tiles.get_window_size().x
                                                    : SK_MAX_COLS;
    init(flag, coord_def(width, max(1, region_height) * char_h));
#else
    init(flag, coord_def(get_number_of_cols(), region_height));
#endif
}

void SkillMenu::init(int flag, const coord_def &region_size)
{
    m_flags = flag;
    init_flags();

    init_experience();

    // How much room do we have? The menu is a grid of fixed-width columns, so
    // everything below is expressed in character cells.
#ifdef USE_TILE_LOCAL
    FontWrapper *font = tiles.get_crt_font();
    const int char_w = font->char_width();
    const int char_h = font->char_height();
    const int cols = max(1, region_size.x / char_w);
    const int rows = max(1, region_size.y / char_h);
#else
    const int cols = max(1, region_size.x);
    const int rows = max(1, region_size.y);
#endif

    m_cols = min(SK_MAX_COLS, cols);

    const bool icons = _icons_fit(m_cols);
    if (icons)
        set_flag(SKMF_SKILL_ICONS);
    else
        clear_flag(SKMF_SKILL_ICONS);

    calc_layout(m_cols, icons);

#ifdef USE_TILE_LOCAL
    if (icons)
    {
        line_height = min((region_size.y - char_h * 6) / SK_ARR_LN,
                          Options.tile_cell_pixels);
        line_height = max(line_height, char_h);
    }
    else
        line_height = char_h;
#endif

    m_min_coord.x = 1;
    m_min_coord.y = 1;
    m_pos = m_min_coord;
    m_ff = new MenuFreeform();

    m_max_coord.x = m_cols + 1;

#ifdef USE_TILE_LOCAL
    m_max_coord.y = rows;
    if (is_set(SKMF_SKILL_ICONS))
        m_ff->set_height(line_height);
#else
    m_max_coord.y = rows + 1;
#endif

    m_ff->init(m_min_coord, m_max_coord, "freeform");
    attach_object(m_ff);
    set_active_object(m_ff);

    if (is_set(SKMF_SPECIAL))
        init_title();

    m_pos.x++;
    for (int col = 0; col < SK_ARR_COL; ++col)
        for (int ln = 0; ln < SK_ARR_LN; ++ln)
            m_skills[ln][col] = SkillMenuEntry(coord_def(m_pos.x
                                                         + m_col_split * col,
                                                         m_pos.y + ln));

    m_pos.y += SK_ARR_LN;
#ifdef USE_TILE_LOCAL
    if (is_set(SKMF_SKILL_ICONS))
        m_pos.y = tiles.to_lines(m_pos.y, line_height);
    else
        ++m_pos.y;
#endif

    // The switches are built first so that we know how many rows they need;
    // the help text then gets whatever is left over.
    build_switches();
    init_button_row(switch_rows());
    place_switches();

    if (m_pos.y < m_max_coord.y - 1)
        shift_bottom_down();

    if (is_set(SKMF_SPECIAL))
        set_title();
    set_skills();
    set_default_help();

    if (is_set(SKMF_EXPERIENCE))
        refresh_display();

    m_highlighter = new BoxMenuHighlighter(this);
    m_highlighter->init(coord_def(-1,-1), coord_def(-1,-1), "highlighter");
    attach_object(m_highlighter);

    m_ff->set_visible(true);
    m_highlighter->set_visible(true);
    refresh_button_row();
    do_skill_enabled_check();
}

/**
 * Pick the columns for this menu, given the width we have available.
 */
void SkillMenu::calc_layout(int cols, bool icons)
{
    const skill_col_tier &tier = *_pick_tier(cols, icons);

    if (2 * _tier_width(tier, icons) > cols)
    {
        // Not enough room even for the most compact layout. Keep going (the
        // menu is still usable through the last column) but say so once: this
        // means the font is too large for the screen, not that the player did
        // anything wrong.
        static bool warned = false;
        if (!warned)
        {
            dprf("[UI-WARN] skill menu needs %d columns, screen has %d",
                 _tier_width(tier, icons) * 2, cols);
            warned = true;
        }
    }

    m_prefix_cells  = _prefix_cells(tier.name);
    m_name_size     = m_prefix_cells + tier.name + (icons ? 4 : 0);
    m_level_size    = tier.level    ? SK_LEVEL_CELLS + 1 : 0;
    m_progress_size = tier.progress ? SK_PROGRESS_CELLS : 0;
    m_apt_size      = tier.apt      ? SK_APT_CELLS + 1 : 0;

    // Width of a single entry, and therefore the offset of column two.
    m_col_split = m_name_size + m_level_size + m_progress_size + m_apt_size
                  + (tier.level ? 1 : 0) + (tier.progress ? 1 : 0)
                  + (tier.apt ? 1 : 0);

    // Below this width the button legends have to be shortened too, or the
    // three of them won't fit on one line.
    m_compact_buttons = cols < 64;
}

static string _format_skill_target(int target)
{
    // Use locale-sensitive decimal marker for consistency with other parts of
    // this menu.
    std::lconv *locale_data = std::localeconv();
    return make_stringf("%d%s%d", target / 10,
                            locale_data->decimal_point, target % 10);
}

static keyfun_action _keyfun_target_input(int &ch)
{
    if (ch == '-')
        return KEYFUN_BREAK; // reset to 0
    // Use the locale decimal point, because atof (used in read_skill_target)
    // is locale-sensitive, as is the output of printf code.
    // `decimal_point` on the result is guaranteed to be non-empty by the
    // standard.
    std::lconv *locale_data = std::localeconv();

    if (ch == CONTROL('K') || ch == CONTROL('D') || ch == CONTROL('W') ||
            ch == CONTROL('U') || ch == CONTROL('A') || ch == CONTROL('E') ||
            ch == CK_ENTER || ch == CK_BKSP || ch == CK_ESCAPE ||
            ch < 0 || // this should get all other special keys
            ch == *locale_data->decimal_point || isadigit(ch))
    {
        return KEYFUN_PROCESS;
    }
    return KEYFUN_IGNORE;
}

int SkillMenu::read_skill_target(skill_type sk)
{
    SkillMenuEntry *entry = find_entry(sk);
    ASSERT(entry);
    EditableTextItem *progress = entry->get_progress();
    ASSERT(progress);

    const bool base = _shown_target_is_base(sk);
    const int old_target = you.get_training_target(sk, base);
    const string prefill = old_target <= 0 ? "0"
                                           : _format_skill_target(old_target);

    progress->set_editable(true, 5);
    progress->set_highlight_colour(RED);

    // for webtiles dialog input
    progress->set_prompt(make_stringf("Enter a %sskill target for %s: ",
                                            base ? "base " : "",
                                            skill_name(sk)));
    progress->set_tag("skill_target");

    edit_result r = progress->edit(&prefill, _keyfun_target_input);

    const char *result_buf = r.text.c_str();

    int input;
    if (r.reader_result == '-')
        input = 0;
    else if (r.reader_result || result_buf[0] == '\0')
    {
        // editing canceled
        cancel_set_target();
        return -1;
    }
    else
    {
        input = round(atof(result_buf) * 10.0);    // TODO: parse fixed point?
        if (input > 270)
        {
            // 27.0 is the maximum target
            set_help("<lightred>Your training target must be 27 or below!</lightred>");
            return -1;
        }
        else
            set_help("");
    }
    you.set_training_target(sk, input, false, base);
    cancel_set_target();
    refresh_display();
    return input;
}

void SkillMenu::clear()
{
    PrecisionMenu::clear(); // deletes m_ff, which deletes its entries
    m_switches.clear();
    m_ff = nullptr;
    m_help_button = nullptr;
    m_middle_button = nullptr;
    m_clear_targets_button = nullptr;
    m_skill_backup = skill_state();
    m_flags = 0;
}

//Public methods
void SkillMenu::clear_flag(int flag)
{
    m_flags &= ~flag;
}

bool SkillMenu::is_set(int flag) const
{
    return m_flags & flag;
}

void SkillMenu::set_flag(int flag)
{
    m_flags |= flag;
}

void SkillMenu::toggle_flag(int flag)
{
    m_flags ^= flag;
}

void SkillMenu::add_item(TextItem* item, const int size, coord_def &coord,
                         bool allow_wrap)
{
    // Column items are placed at an absolute x: wrapping one of them would
    // drop that column's cell onto the next row and the whole table comes
    // apart (a narrow screen used to draw the "Skill"/"Level" header twice,
    // one row apart, for exactly this reason). Only the button and switch rows
    // flow onto new lines.
    if (allow_wrap && coord.x + size > m_max_coord.x)
    {
        coord.x = 1;
        ++coord.y;
    }
    item->set_bounds(coord, coord_def(coord.x + size, coord.y + 1));
    item->set_visible(true);
    m_ff->attach_item(item);
    if (size)
        coord.x += size + 1;
}

void SkillMenu::cancel_help()
{
    clear_flag(SKMF_HELP);
    refresh_names();
    set_default_help();
}

/**
 * Does the player have at least one skill enabled?
 * Side effect: will set an error message in the help line if not.
 *
 * @return true if the check passes: either a skill is enabled or no skills
 *         can be enabled.
 */
bool SkillMenu::do_skill_enabled_check()
{
    if (skills_being_trained())
        return true;

    if (trainable_skills())
    {
        // Shouldn't happen, but crash rather than locking the player in the
        // menu. Training will be fixed up on load.
        ASSERT(!you.has_mutation(MUT_DISTRIBUTED_TRAINING));
        set_help("<lightred>You need to enable at least one skill.</lightred>");
        // It can be confusing if the only trainable skills are hidden. Turn on
        // SKM_SHOW_ALL if so.
        if (get_state(SKM_SHOW) == SKM_SHOW_DEFAULT)
        {
            bool showing_trainable = false;
            for (skill_type sk : _shown_skills(SKM_SHOW_DEFAULT))
                if (can_enable_skill(sk))
                {
                    showing_trainable = true;
                    break;
                }
            if (!showing_trainable)
                toggle(SKM_SHOW);
        }
        return false;
    }
    return true;
}

void SkillMenu::reset()
{
    finish_experience(false);
    clear();
}

bool SkillMenu::exit()
{
    if (crawl_state.seen_hups)
        return true;

    // Before we exit, make sure there's at least one skill enabled.
    if (!do_skill_enabled_check())
        return false;

    return true;
}

#ifdef USE_TILE_LOCAL
int SkillMenu::get_line_height()
{
    return line_height;
}
#endif

int SkillMenu::get_raw_skill_level(skill_type sk)
{
    return m_skill_backup.skills[sk];
}

int SkillMenu::get_saved_skill_level(skill_type sk, bool real)
{
    if (real)
        return m_skill_backup.real_skills[sk];
    else
        return m_skill_backup.changed_skills[sk];
}

skill_menu_state SkillMenu::get_state(skill_menu_switch sw)
{
    if (is_set(SKMF_EXPERIENCE))
    {
        switch (sw)
        {
        case SKM_MODE:  return SKM_MODE_MANUAL;
        case SKM_DO:    return SKM_DO_FOCUS;
        case SKM_VIEW:  return SKM_VIEW_NEW_LEVEL;
        default:        return !m_switches[sw] ? SKM_NONE
                                               : m_switches[sw]->get_state();
        }
    }
    else if (!m_switches[sw])
    {
        if (you.has_mutation(MUT_DISTRIBUTED_TRAINING))
        {
            switch (sw)
            {
            case SKM_MODE:  return SKM_MODE_MANUAL;
            case SKM_DO:    return SKM_DO_FOCUS;
            case SKM_SHOW:  return SKM_SHOW_ALL;
            default:        return SKM_NONE;
            }
        }
        else
            return SKM_NONE;
    }
    else
        return m_switches[sw]->get_state();
}

void SkillMenu::set_target_mode()
{
    // Nothing to set a target in if the view column didn't fit on screen.
    if (m_progress_size <= 0)
        return;

    if (get_state(SKM_VIEW) != SKM_VIEW_TARGETS && m_switches[SKM_VIEW])
    {
        m_switches[SKM_VIEW]->set_state(SKM_VIEW_TARGETS);
        m_switches[SKM_VIEW]->update();
        refresh_display();
    }
    set_flag(SKMF_SET_TARGET);
    refresh_names();
}

void SkillMenu::cancel_set_target()
{
    clear_flag(SKMF_SET_TARGET);
    refresh_names();
}

void SkillMenu::clear_targets()
{
    if (get_state(SKM_VIEW) != SKM_VIEW_TARGETS)
        return;
    you.clear_all_training_targets();
    refresh_display();
}

void SkillMenu::help()
{
    if (!is_set(SKMF_HELP))
    {
        string text;
        if (is_set(SKMF_SIMPLE))
            text = hints_skills_description_info();
        else
            text = "Press the letter of a skill to read its description.\n"
                   "Press <w>?</w> for a general explanation"
                   " of skilling and the various toggles.";
        set_help(text);
    }
    else
    {
        if (!is_set(SKMF_SIMPLE))
            show_skill_menu_help();
        set_default_help();
    }
    toggle_flag(SKMF_HELP);
    refresh_names();
}

void SkillMenu::select(skill_type sk, int keyn)
{
    if (is_set(SKMF_HELP))
        show_description(sk);
    else if (skm.get_state(SKM_VIEW) == SKM_VIEW_TARGETS
                                            && skm.is_set(SKMF_SET_TARGET))
    {
        read_skill_target(sk);
    }
    else if (get_state(SKM_DO) == SKM_DO_PRACTISE
             || get_state(SKM_DO) == SKM_DO_FOCUS)
    {
        toggle_practise(sk, keyn);
        if (get_state(SKM_VIEW) == SKM_VIEW_TRAINING || is_set(SKMF_EXPERIENCE)
            || keyn >= 'A' && keyn <= 'Z')
        {
            refresh_display();
        }
    }
}

static void _toggle_skill_training_mode()
{
    you.auto_training = !you.auto_training;
    Options.default_manual_training = !you.auto_training;
    Options.prefs_dirty = true;
    std::swap(you.train, you.train_alt);
    reset_training();
}

void SkillMenu::toggle(skill_menu_switch sw)
{
    if (!m_switches[sw]->toggle())
        return;

    switch (sw)
    {
    case SKM_MODE:
        _toggle_skill_training_mode();
        break;
    case SKM_DO:
        you.skill_menu_do = get_state(SKM_DO);
        refresh_names();
        if (m_ff->get_active_item() != nullptr
            && !m_ff->get_active_item()->can_be_highlighted())
        {
            m_ff->activate_default_item();
        }
        break;
    case SKM_SHOW:
        set_skills();
        break;
    case SKM_VIEW:
        you.skill_menu_view = get_state(SKM_VIEW);
        break;
    case SKM_LEVEL: break;
    }
    refresh_display();
    set_help(m_switches[sw]->get_help());
}

// Private methods
SkillMenuEntry* SkillMenu::find_entry(skill_type sk)
{
    for (int col = 0; col < SK_ARR_COL; ++col)
        for (int ln = 0; ln < SK_ARR_LN; ++ln)
            if (m_skills[ln][col].get_skill() == sk)
                return &m_skills[ln][col];

    return nullptr;
}

void SkillMenu::init_flags()
{
    if (crawl_state.game_is_hints_tutorial())
        set_flag(SKMF_SIMPLE);
    else
        set_flag(SKMF_APTITUDE);

    for (unsigned int i = 0; i < NUM_SKILLS; ++i)
    {
        skill_type type = skill_type(i);
        if (you.skill(type, 10) > you.skill(type, 10, true))
            set_flag(SKMF_ENHANCED);
        else if (you.skill(type, 10) < you.skill(type, 10, true))
            set_flag(SKMF_REDUCED);
    }
}

void SkillMenu::init_title()
{
    m_title = new NoSelectTextItem();
    m_title->set_bounds(m_pos,
                        coord_def(m_max_coord.x, m_pos.y + 1));
    ++m_pos.y;
    m_title->set_fg_colour(WHITE);
    m_ff->attach_item(m_title);
    m_title->set_visible(true);
}

void SkillMenu::init_button_row(int switch_rows)
{
    m_help = new FormattedTextItem();
    int help_height = 3;
    if (is_set(SKMF_SIMPLE))
    {
        // We just assume that the player won't learn too many skills while
        // in tutorial/hint mode.
        m_pos.y -= 1;
        help_height += 2;
    }

    // The button row and the switch row have to stay on screen: they are the
    // only way to change the training mode on a touch screen. The help text is
    // the least important part, so it gets whatever is left -- and disappears
    // entirely if there is nothing left.
    int button_rows = 1;
    if (!is_set(SKMF_SPECIAL) && _button_row_width(m_compact_buttons) > m_cols)
        button_rows = 2;

    const int room = m_max_coord.y - m_pos.y - button_rows - switch_rows;
    if (room < help_height)
        help_height = max(0, room);

    m_help->set_bounds(m_pos, coord_def(m_max_coord.x, m_pos.y + help_height));
    m_pos.y += help_height;
    m_ff->attach_item(m_help);
    m_help->set_fg_colour(LIGHTGREY);
    m_help->set_visible(help_height > 0);

    if (!is_set(SKMF_SPECIAL))
    {
        // left button always display help.
        m_help_button = new FormattedTextItem();
        m_help_button->set_id(SKM_HELP);
        m_help_button->add_hotkey('?');
        m_help_button->set_highlight_colour(YELLOW);
        add_item(m_help_button, m_compact_buttons ? 8 : 23, m_pos);

        // middle button is used to display [a-z] legends, and also to set a
        // skill target in the proper mode.
        m_middle_button = new FormattedTextItem();
        m_middle_button->add_hotkey('=');
        m_middle_button->set_id(SKM_SET_TARGET);
        m_middle_button->set_highlight_colour(YELLOW);
        add_item(m_middle_button, m_compact_buttons ? 11 : 24, m_pos);

        // right button is either blank or shows target clearing options.
        m_clear_targets_button = new FormattedTextItem();
        m_clear_targets_button->set_id(SKM_CLEAR_TARGETS);
        m_clear_targets_button->add_hotkey('-');
        m_clear_targets_button->set_highlight_colour(YELLOW);
        add_item(m_clear_targets_button, m_compact_buttons ? 10 : 25, m_pos);
        refresh_button_row();
    }
}

/**
 * Build the toggle switches, without placing them. init() needs to know how
 * many rows they take before it can size the help text.
 */
void SkillMenu::build_switches()
{
    // On a narrow screen the trailing labels ("mode", "skill", "skills") cost
    // more room than the switch they describe, and the switch text already
    // says what it does.
    const char *mode_label  = m_compact_buttons ? "" : "mode";
    const char *skill_label = m_compact_buttons ? "" : "skill";
    const char *show_label  = m_compact_buttons ? "" : "skills";
    const char *level_label = m_compact_buttons ? "" : "level";

    SkillMenuSwitch* sw;
    if (!you.has_mutation(MUT_DISTRIBUTED_TRAINING))
    {
        sw = new SkillMenuSwitch(mode_label, '/');
        m_switches[SKM_MODE] = sw;
        sw->add(SKM_MODE_AUTO);
        if (!is_set(SKMF_SPECIAL) && !is_set(SKMF_SIMPLE))
            sw->add(SKM_MODE_MANUAL);
        if (!you.auto_training)
            sw->set_state(SKM_MODE_MANUAL);
        sw->update();
        sw->set_id(SKM_MODE);

        sw = new SkillMenuSwitch(skill_label, '|');
        m_switches[SKM_DO] = sw;
        if (!is_set(SKMF_EXPERIENCE)
            && (is_set(SKMF_SIMPLE) || Options.skill_focus != SKM_FOCUS_ON))
        {
            sw->add(SKM_DO_PRACTISE);
        }
        if (!is_set(SKMF_SIMPLE) && Options.skill_focus != SKM_FOCUS_OFF)
            sw->add(SKM_DO_FOCUS);

        sw->set_state(you.skill_menu_do);
        sw->add_hotkey('\t');
        sw->update();
        sw->set_id(SKM_DO);

        sw = new SkillMenuSwitch(show_label, '*');
        m_switches[SKM_SHOW] = sw;
        sw->add(SKM_SHOW_DEFAULT);
        if (!is_set(SKMF_SIMPLE))
        {
            sw->add(SKM_SHOW_ALL);
            if (Options.default_show_all_skills)
                sw->set_state(SKM_SHOW_ALL);
        }
        sw->update();
        sw->set_id(SKM_SHOW);
    }

    if (is_set(SKMF_CHANGED))
    {
        sw = new SkillMenuSwitch(level_label, '_');
        m_switches[SKM_LEVEL] = sw;
        sw->add(SKM_LEVEL_ENHANCED);
        sw->add(SKM_LEVEL_NORMAL);
        sw->update();
        sw->set_id(SKM_LEVEL);
    }

    sw = new SkillMenuSwitch("", '!');
    m_switches[SKM_VIEW] = sw;
    if (!is_set(SKMF_SPECIAL) || you.wizard)
    {
        sw->add(SKM_VIEW_TRAINING);

        sw->add(SKM_VIEW_COST);

        if (!you.auto_training)
            sw->set_state(SKM_VIEW_COST);

        // Without a visible view column there is nowhere to show a target.
        if (!you.has_mutation(MUT_DISTRIBUTED_TRAINING) && m_progress_size > 0)
            sw->add(SKM_VIEW_TARGETS);
    }

    if (you.wizard)
    {
        sw->add(SKM_VIEW_PROGRESS);
        sw->add(SKM_VIEW_POINTS);
    }

    if (is_set(SKMF_SPECIAL))
    {
        sw->add(SKM_VIEW_NEW_LEVEL);
        sw->set_state(SKM_VIEW_NEW_LEVEL);
    }
    else
        sw->set_state(you.skill_menu_view);

    sw->update();
    sw->set_id(SKM_VIEW);
}

void SkillMenu::place_switches()
{
    // The switches always start on a line of their own: sharing a line with
    // the last legend button leaves them wrapped into a ragged column on
    // narrow screens.
    m_pos.x = 1;
    ++m_pos.y;
    for (auto &entry : m_switches)
        add_item(entry.second, entry.second->size(), m_pos);
}

/**
 * Number of rows the switches will occupy, using the same wrapping rule as
 * add_item().
 */
int SkillMenu::switch_rows() const
{
    int rows = 1;
    int x = 1;
    for (const auto &entry : m_switches)
    {
        const int size = entry.second->size();
        if (size <= 0)
            continue;
        if (x + size > m_max_coord.x)
        {
            x = 1;
            ++rows;
        }
        x += size + 1;
    }
    return rows;
}

void SkillMenu::refresh_display()
{
    if (is_set(SKMF_EXPERIENCE))
    {
        // train_skills mutates you.training (when 27 is reached), so save and
        // restore it. We cannot use m_skill_backup.restore_training here,
        // because that respects our skills, and when displaying the menu we
        // need to have updated skill values and the old training values.
        const FixedVector<unsigned int, NUM_SKILLS> saved_training = you.training;
        train_skills(true);
        you.training = saved_training;
    }

    for (int ln = 0; ln < SK_ARR_LN; ++ln)
        for (int col = 0; col < SK_ARR_COL; ++col)
            m_skills[ln][col].refresh(true);

    if (is_set(SKMF_EXPERIENCE))
        m_skill_backup.restore_levels();
    refresh_button_row();
}

void SkillMenu::refresh_button_row()
{
    if (is_set(SKMF_SPECIAL))
        return;

    // On narrow screens the legends have to be short enough for the three
    // buttons to share one line; the keys themselves are what matters.
    const bool compact = m_compact_buttons;
    const string helpstring = "[<yellow>?</yellow>] ";
    const string azstring = "[<yellow>a</yellow>-<yellow>z</yellow>] ";

    string legend = compact ? "Help" :
                    is_set(SKMF_SIMPLE) ? "Skill descriptions" : "Help";
    string midlegend = "";
    string clearlegend = "";
    if (is_set(SKMF_HELP))
    {
        legend = compact ? "<w>Back</w>" :
                 is_set(SKMF_SIMPLE) ? "Return to skill selection"
                                     : "<w>Help</w>";
        midlegend = azstring + "skill descriptions";
    }
    else if (!is_set(SKMF_SIMPLE) && get_state(SKM_VIEW) == SKM_VIEW_TARGETS)
    {
        if (is_set(SKMF_SET_TARGET))
        {
            midlegend = azstring + "set skill target";
            clearlegend = compact ? "[<yellow>-</yellow>] clear"
                                  : "[<yellow>-</yellow>] clear selected target";
        }
        else
        {
            midlegend = compact ? "[<yellow>=</yellow>] target"
                                : "[<yellow>=</yellow>] set a skill target";
            clearlegend = compact ? "[<yellow>-</yellow>] clear"
                                  : "[<yellow>-</yellow>] clear all targets";
        }
    }
    // SKM_VIEW_TARGETS is unavailable for Gnolls, and for screens without a
    // view column to show the target in.
    else if (!you.has_mutation(MUT_DISTRIBUTED_TRAINING) && m_progress_size > 0)
        midlegend = compact ? "[<yellow>=</yellow>] target"
                            : "[<yellow>=</yellow>] set a skill target";

    m_help_button->set_text(helpstring + legend);
    m_middle_button->set_text(midlegend);
    m_clear_targets_button->set_text(clearlegend + "\n");
}

void SkillMenu::refresh_names()
{
    SkillMenuEntry::m_letter = '9';
    bool default_set = false;
    for (int col = 0; col < SK_ARR_COL; ++col)
        for (int ln = 0; ln < SK_ARR_LN; ++ln)
        {
            SkillMenuEntry& skme = m_skills[ln][col];
            if (!default_set && skme.is_selectable())
            {
                m_ff->set_default_item(skme.get_name_item());
                default_set = true;
            }
            skme.set_name(false);
        }
    set_links();
    if (m_ff->get_active_item() != nullptr
        && !m_ff->get_active_item()->can_be_highlighted())
    {
        m_ff->activate_default_item();
    }
    refresh_button_row();
}

void SkillMenu::set_default_help()
{
    string text;
    if (is_set(SKMF_EXPERIENCE))
    {
        text = "Select the skills you want to be trained. "
               "The chosen skills will be raised to the level shown in "
               "<cyan>cyan</cyan>.";
    }
    else if (is_set(SKMF_SIMPLE))
        text = hints_skills_info();
    else
    {
        if (!is_set(SKMF_MANUAL))
            text = m_switches[SKM_VIEW]->get_help();

        if (get_state(SKM_LEVEL) == SKM_LEVEL_ENHANCED)
            text += m_switches[SKM_LEVEL]->get_help() + " ";
        else
            text += "The species aptitude is in <white>white</white>. ";

        if (is_set(SKMF_MANUAL))
            text += "Bonus from skill manuals is in <lightred>red</lightred>. ";
    }

    m_help->set_text(text);
}

void SkillMenu::set_help(string msg)
{
    if (msg.empty())
        set_default_help();
    else
        m_help->set_text(msg);
}

void SkillMenu::set_skills()
{
    int previous_active;
    if (m_ff->get_active_item() != nullptr)
        previous_active = m_ff->get_active_item()->get_id();
    else
        previous_active = -1;

    SkillMenuEntry::m_letter = '9';
    bool default_set = false;
    clear_flag(SKMF_MANUAL);

    int col = 0, ln = 0;

    const skill_set shown = _shown_skills(get_state(SKM_SHOW));

    for (int i = 0; i < ndisplayed_skills; ++i)
    {
        skill_type sk = skill_display_order[i];
        SkillMenuEntry& skme = m_skills[ln][col];

        if (sk == SK_COLUMN_BREAK)
        {
            while (ln < SK_ARR_LN)
            {
                m_skills[ln][col].set_skill();
                ln++;
            }
            col++;
            ln = 0;
            continue;
        }
        else if (!is_invalid_skill(sk) && !shown.count(sk))
            continue;
        else
        {
            skme.set_skill(sk);
            if (!default_set && skme.is_selectable())
            {
                m_ff->set_default_item(skme.get_name_item());
                default_set = true;
            }
        }
        ++ln;
    }
    if (previous_active != -1)
        m_ff->set_active_item(previous_active);

    set_links();
}

void SkillMenu::toggle_practise(skill_type sk, int keyn)
{
    ASSERT(!is_useless_skill(sk));
    if (keyn >= 'A' && keyn <= 'Z')
        you.train.init(TRAINING_DISABLED);
    if (get_state(SKM_DO) == SKM_DO_PRACTISE)
        set_training_status(sk, you.train[sk] ? TRAINING_DISABLED : TRAINING_ENABLED);
    else if (get_state(SKM_DO) == SKM_DO_FOCUS)
        set_training_status(sk, (training_status)((you.train[sk] + 1) % NUM_TRAINING_STATUSES));
    else
        die("Invalid state.");
    reset_training();
    if (is_magic_skill(sk) && you.has_mutation(MUT_INNATE_CASTER))
    {
        // This toggles every single magic skill, so let's just regenerate the display.
        refresh_display();
        return;
    }

    // Otherwise, only toggle the affected skill button.
    SkillMenuEntry* skme = find_entry(sk);
    skme->set_name(true);
    const vector<int> hotkeys = skme->get_name_item()->get_hotkeys();

    if (!hotkeys.empty())
    {
        int letter;
        letter = hotkeys[0];
        ASSERT(letter != '9'); // if you get here, make the skill menu smaller
        if (letter == 'z')
            letter = '0';
        else
            ++letter;

        MenuItem* next_item = m_ff->find_item_by_hotkey(letter);
        if (next_item != nullptr)
        {
            if (m_ff->get_active_item() != nullptr && keyn == CK_ENTER)
                m_ff->set_active_item(next_item);
            else
                m_ff->set_default_item(next_item);
        }
    }
}

void SkillMenu::set_title()
{
    string t;
    if (is_set(SKMF_EXPERIENCE))
    {
        t = "You have gained great experience. "
            "Select the skills to train.";
    }

    m_title->set_text(t);
}

void SkillMenu::shift_bottom_down()
{
    const coord_def down(0, 1);
    m_help->move(down);
    for (auto &entry : m_switches)
        entry.second->move(down);

    if (m_help_button)
    {
        m_help_button->move(down);
        m_middle_button->move(down);
        m_clear_targets_button->move(down);
    }
}

void SkillMenu::show_description(skill_type sk)
{
    describe_skill(sk);
}

TextItem* SkillMenu::find_closest_selectable(int start_ln, int col)
{
    int delta = 0;
    while (1)
    {
        int ln_up = max(0, start_ln - delta);
        int ln_down = min(SK_ARR_LN, start_ln + delta);
        if (m_skills[ln_up][col].is_selectable())
            return m_skills[ln_up][col].get_name_item();
        else if (m_skills[ln_down][col].is_selectable())
            return m_skills[ln_down][col].get_name_item();
        else if (ln_up == 0 && ln_down == SK_ARR_LN)
            return nullptr;

        ++delta;
    }
}

void SkillMenu::set_links()
{
    TextItem* top_left = nullptr;
    TextItem* top_right = nullptr;
    TextItem* bottom_left = nullptr;
    TextItem* bottom_right = nullptr;

    for (int ln = 0; ln < SK_ARR_LN; ++ln)
    {
        if (m_skills[ln][0].is_selectable())
        {
            TextItem* left = m_skills[ln][0].get_name_item();
            left->set_link_up(nullptr);
            left->set_link_down(nullptr);
            left->set_link_right(find_closest_selectable(ln, 1));
            if (top_left == nullptr)
                top_left = left;
            bottom_left = left;
        }
        if (m_skills[ln][1].is_selectable())
        {
            TextItem* right = m_skills[ln][1].get_name_item();
            right->set_link_up(nullptr);
            right->set_link_down(nullptr);
            right->set_link_left(find_closest_selectable(ln, 0));
            if (top_right == nullptr)
                top_right = right;
            bottom_right = right;
        }
    }
    if (top_left != nullptr)
    {
        top_left->set_link_up(bottom_right);
        bottom_left->set_link_down(top_right);
    }
    if (top_right != nullptr)
    {
        top_right->set_link_up(bottom_left);
        bottom_right->set_link_down(top_left);
    }
}

class UISkillMenu : public Widget
{
public:
    UISkillMenu(int _flag) : flag(_flag) {};
    ~UISkillMenu() {};

    virtual void _render() override;
    virtual SizeReq _get_preferred_size(Direction dim, int prosp_width) override;
    virtual void _allocate_region() override;
#ifdef USE_TILE_LOCAL
    virtual bool on_event(const Event& ev) override;
#endif

protected:
    int flag;
};

SizeReq UISkillMenu::_get_preferred_size(Direction dim, int /*prosp_width*/)
{
#ifdef USE_TILE_LOCAL
    SizeReq ret;
    const FontWrapper *font = tiles.get_crt_font();
    const int f = dim ? (int)font->char_height() : (int)font->char_width();

    if (dim)
    {
        // Rows: the entry grid (SK_ARR_LN) plus the title, help, button and
        // switch rows.
        ret = { SK_ARR_LN + 6, SK_ARR_LN + 20 };
    }
    else
    {
        // Columns: report the width the menu will actually use at this screen
        // size, and allow it to shrink down to the most compact layout so that
        // a narrow window doesn't get a popup wider than itself.
        ret = { SK_MIN_COLS, _menu_width_cells(ui::narrow::screen_columns()) };
    }

    ret.min *= f;
    ret.nat *= f;

    return ret;
#else
    if (!dim)
        return { SK_MIN_COLS, SK_MAX_COLS };
    else
        return { 24, SK_ARR_LN + 12 };
#endif
}

void UISkillMenu::_allocate_region()
{
    skm.reset();
    skm.init(flag, coord_def(m_region.width, m_region.height));
}

void UISkillMenu::_render()
{
#ifdef USE_TILE_LOCAL
    GLW_3VF t = {(float)m_region.x, (float)m_region.y, 0}, s = {1, 1, 1};
    glmanager->set_transform(t, s);
#endif
    skm.draw_menu();
#ifdef USE_TILE_LOCAL
    glmanager->reset_transform();
#endif
}

#ifdef USE_TILE_LOCAL
bool UISkillMenu::on_event(const Event& ev)
{
    if (ev.type() != Event::Type::MouseMove
     && ev.type() != Event::Type::MouseDown
     && ev.type() != Event::Type::MouseWheel)
    {
        return Widget::on_event(ev);
    }

    const auto mouse_event = static_cast<const MouseEvent&>(ev);

    wm_mouse_event mev = ui::to_wm_event(mouse_event);
    mev.px -= m_region.x;
    mev.py -= m_region.y;

    int key = skm.handle_mouse(mev);
    if (key && key != CK_NO_KEY)
    {
        wm_keyboard_event fake_key = {0};
        fake_key.keysym.sym = key;
        KeyEvent key_ev(Event::Type::KeyDown, fake_key);
        Widget::on_event(key_ev);
    }

    if (ev.type() == Event::Type::MouseMove)
        _expose();

    return true;
}
#endif

#ifdef __ANDROID__
namespace
{

struct touch_skill_button
{
    shared_ptr<MenuButton> button = make_shared<MenuButton>();
    shared_ptr<Text> label = make_shared<Text>();

    touch_skill_button(const string &text, const function<void()> &activate,
                       function<void()> inspect = {}, function<void()> only = {})
    {
        label->set_text(text);
        label->set_wrap_text(true);
        label->set_margin_for_sdl(6, 5);
        button->set_child(label);
        button->on_activate_event([activate](const ActivateEvent&) {
            activate();
            return true;
        });
        // Java sends a touchscreen press only after a tap has completed.
        // Handle it before SDL can discard the release during a layout change.
        button->on_mousedown_event([activate, inspect, only](const MouseEvent &event) {
            if (event.button() == MouseEvent::Button::Right && inspect)
                inspect();
            else if (event.button() != MouseEvent::Button::Left)
                return false;
            else if (only && (wm->get_mod_state() & TILES_MOD_SHIFT))
                only();
            else
                activate();
            return true;
        });
    }
};

class TouchSkillList : public Scroller
{
public:
    void set_touch_scrolling(bool enabled)
    {
        enabled_for_touch = enabled;
        if (enabled)
            _queue_allocation();
        else
            mobile_skill_scroll_region(0, 0, 0, 0);
    }

private:
    bool enabled_for_touch = true;

    void _allocate_region() override
    {
        Scroller::_allocate_region();
        if (enabled_for_touch)
            mobile_skill_scroll_region(m_region.x, m_region.y, m_region.width, m_region.height);
    }
};

void choose_touch_skill_target(skill_type skill, bool use_base)
{
    const bool base = _visible_skill_target_is_base(skill, use_base);
    const int current = you.get_training_target(skill, base);
    string input = current ? make_stringf("%d.%d", current / 10, current % 10) : "";
    bool replace_input = current > 0;
    bool done = false;
    auto content = make_shared<Box>(Widget::VERT, Box::EXPAND_H);
    content->set_cross_alignment(Widget::STRETCH);
    content->max_size().width = 625;
    auto heading = make_shared<Text>(formatted_string(
        make_stringf("%s target", skill_name(skill)), LIGHTCYAN));
    heading->set_wrap_text(true);
    content->add_child(heading);

    auto value = make_shared<Text>();
    value->set_wrap_text(true);
    value->set_margin_for_sdl(6, 5);
    const auto update = [&] {
        value->set_text(input.empty() ? formatted_string("0-27.0", LIGHTGREY)
                                      : formatted_string(input, YELLOW));
    };
    const auto type = [&](char ch) {
        if (ch == ',')
            ch = '.';
        if (replace_input)
        {
            input.clear();
            replace_input = false;
        }
        const auto decimal = input.find('.');
        if (ch == '.')
        {
            if (decimal == string::npos)
                input += input.empty() ? "0." : ".";
        }
        else if (decimal == string::npos)
        {
            if (input == "0")
                input.clear();
            if (input.size() < 2)
                input += ch;
        }
        else if (decimal + 1 == input.size())
            input += ch;
        update();
    };
    const auto backspace = [&] {
        replace_input = false;
        if (!input.empty())
            input.pop_back();
        update();
    };
    const auto apply = [&](bool clear) {
        const auto decimal = input.find('.');
        const int integer = atoi(input.c_str());
        const int fraction = decimal != string::npos && decimal + 1 < input.size()
                             ? input[decimal + 1] - '0' : 0;
        const int target = clear ? 0 : integer * 10 + fraction;
        if (target > MAX_SKILL_LEVEL * 10)
        {
            value->set_text(formatted_string("Max 27.0", LIGHTRED));
            return;
        }
        you.set_training_target(skill, target, false, base);
        done = true;
    };
    update();
    content->add_child(value);

    const char *keys[] = { "123", "456", "789", ".0<" };
    for (auto line : keys)
    {
        auto row = make_shared<Box>(Widget::HORZ, Box::EXPAND_H);
        for (const char *ch = line; *ch; ++ch)
        {
            const char key = *ch;
            const touch_skill_button number(key == '<' ? "Del" : string(1, key), [&, key] {
                if (key == '<')
                    backspace();
                else
                    type(key);
            });
            number.label->set_text(key == '<' ? formatted_string("Del", LIGHTRED)
                                              : formatted_string(string(1, key), WHITE));
            number.button->expand_h = true;
            row->add_child(number.button);
        }
        content->add_child(row);
    }

    auto commands = make_shared<Box>(Widget::HORZ, Box::EXPAND_H);
    const touch_skill_button cancel("Cancel", [&] { done = true; });
    const touch_skill_button clear("Clear", [&] { apply(true); });
    clear.label->set_text(formatted_string("Clear", LIGHTRED));
    cancel.button->expand_h = clear.button->expand_h = true;
    commands->add_child(cancel.button);
    commands->add_child(clear.button);
    content->add_child(commands);
    const touch_skill_button confirm("Set target", [&] { apply(false); });
    confirm.label->set_text(formatted_string("Set target", YELLOW));
    content->add_child(confirm.button);
    content->on_hotkey_event([&](const KeyEvent &ev) {
        const int key = numpad_to_regular(ev.key(), true);
        if (key == CK_ESCAPE)
            done = true;
        else if (key == CK_ENTER)
            apply(false);
        else if (key == '-')
            apply(true);
        else if (key == CK_BKSP || key == CK_DELETE)
            backspace();
        else if (key == CONTROL('U'))
        {
            input.clear();
            replace_input = false;
            update();
        }
        else if (isadigit(key) || key == '.' || key == ',')
            type(key);
        else
            return false;
        return true;
    });

    ui::run_layout(make_shared<ui::Popup>(content), done);
}

const char *touch_skill_view_name(skill_menu_state view)
{
    switch (view)
    {
    case SKM_VIEW_TRAINING: return "Training %";
    case SKM_VIEW_COST: return "Cost";
    case SKM_VIEW_TARGETS: return "Targets";
    case SKM_VIEW_PROGRESS: return "Progress";
    case SKM_VIEW_POINTS: return "Points";
    default: return "";
    }
}

class TouchSkills
{
public:
    void run();

private:
    struct row
    {
        skill_type skill;
        touch_skill_button control;
    };

    bool done = false;
    bool details = false, target_mode = false;
    bool show_all = Options.default_show_all_skills;
    bool use_base = true;
    bool levels_differ = false;
    const bool distributed = you.has_mutation(MUT_DISTRIBUTED_TRAINING);
    skill_menu_state view = SKM_VIEW_TRAINING;
    vector<skill_menu_state> views;
    vector<row> rows;
    shared_ptr<TouchSkillList> scroller = make_shared<TouchSkillList>();
    shared_ptr<Text> title = make_shared<Text>();
    shared_ptr<Text> mode_label, filter_label, view_label, help_label;
    shared_ptr<Text> focus_label, level_label, target_label;
    shared_ptr<MenuButton> clear_button;

    void refresh();
    void set_view(skill_menu_state next);
    void choose_view();
    void toggle_focus();
    void help();
    void inspect(skill_type skill);
    void select(skill_type skill, bool only = false);
    void close();
    bool key(int key);
};

void TouchSkills::refresh()
{
    const skill_set shown = _shown_skills(show_all ? SKM_SHOW_ALL : SKM_SHOW_DEFAULT);
    mode_label->set_text(formatted_string(distributed || you.auto_training ? "Auto" : "Manual",
                                          distributed ? LIGHTGREY : LIGHTCYAN));
    filter_label->set_text(formatted_string(show_all ? "All" : "Known", LIGHTCYAN));
    help_label->set_text(formatted_string(details ? "Back" : "Help", LIGHTBLUE));
    formatted_string view_text("View: ", LIGHTBLUE);
    view_text.textcolour(LIGHTCYAN);
    view_text += touch_skill_view_name(view);
    view_label->set_text(view_text);
    focus_label->set_text(formatted_string(
        you.skill_menu_do == SKM_DO_FOCUS ? "Tap: Focus" : "Tap: Train", LIGHTCYAN));
    level_label->set_text(formatted_string(use_base ? "Base level" : "Adjusted", LIGHTCYAN));
    target_label->set_text(target_mode ? formatted_string("Cancel target", LIGHTGREY)
                                      : formatted_string("Set target", YELLOW));
    clear_button->set_visible(!distributed && view == SKM_VIEW_TARGETS && !target_mode);
    title->set_text(target_mode ? formatted_string("Pick a skill", YELLOW)
                               : formatted_string(details ? "Details" : "Skills", WHITE));

    for (auto &entry : rows)
    {
        const skill_type skill = entry.skill;
        const bool visible = shown.count(skill);
        entry.control.button->set_visible(visible);
        if (!visible)
            continue;

        const int level = you.skill(skill, 10, use_base);
        const bool mastered = you.skills[skill] == MAX_SKILL_LEVEL;
        formatted_string text(skill_name(skill),
                              _skill_level_colour(skill, !use_base, details, mastered));
        text.cprintf("\n%s  ", _format_skill_target(level).c_str());
        if (mastered)
            text += formatted_string("Max", YELLOW);
        else if (distributed)
            text += formatted_string("Auto", LIGHTGREY);
        else if (you.train[skill] == TRAINING_FOCUSED)
            text += formatted_string("Focus", LIGHTGREEN);
        else if (you.train[skill] == TRAINING_ENABLED)
            text += formatted_string("On", LIGHTGREY);
        else
            text += formatted_string("Off", DARKGREY);

        if (view == SKM_VIEW_TARGETS && can_enable_skill(skill))
        {
            const bool base = _visible_skill_target_is_base(skill, use_base);
            const int target = you.get_training_target(skill, base);
            if (target)
            {
                text += formatted_string("\nTarget ", LIGHTBLUE);
                text += formatted_string(_format_skill_target(target),
                                         target_met(skill, base) ? DARKGREY : LIGHTCYAN);
            }
            else if (target_mode)
                text += formatted_string("\nSet target", YELLOW);
            else
                text += formatted_string("\nNo target", DARKGREY);
        }
        else if (view == SKM_VIEW_COST)
        {
            const float cost = scaled_skill_cost(skill);
            if (cost > 0 && you.skills[skill] != MAX_SKILL_LEVEL)
            {
                text += formatted_string("\nCost ", LIGHTBLUE);
                text += formatted_string(make_stringf("%.*f", cost < 100 ? 1 : 0, cost),
                                         you.skill_manual_points[skill] ? LIGHTRED : CYAN);
                text += formatted_string("  Apt ", LIGHTBLUE);
                text += formatted_string(make_stringf("%+d", species_apt(skill, you.species)),
                                         WHITE);
            }
        }
        else if (view == SKM_VIEW_PROGRESS)
            text += formatted_string(make_stringf("\n%d%%", get_skill_progress(skill, 100)), CYAN);
        else if (view == SKM_VIEW_POINTS)
            text += formatted_string("\n" + to_string(you.skill_points[skill]), LIGHTGREY);
        else if (view == SKM_VIEW_TRAINING)
            text += formatted_string(make_stringf("  %u%%", you.training[skill]),
                                     you.training[skill] ? BROWN : DARKGREY);
        entry.control.label->set_text(text);
    }
}

void TouchSkills::inspect(skill_type skill)
{
    scroller->set_touch_scrolling(false);
    describe_skill(skill);
    scroller->set_touch_scrolling(true);
}

void TouchSkills::select(skill_type skill, bool only)
{
    if (details)
        inspect(skill);
    else if (can_enable_skill(skill))
    {
        if (target_mode)
        {
            scroller->set_touch_scrolling(false);
            choose_touch_skill_target(skill, use_base);
            target_mode = false;
            scroller->set_touch_scrolling(true);
        }
        else
        {
            if (only)
                you.train.init(TRAINING_DISABLED);
            const auto current = you.train[skill];
            const auto next = you.skill_menu_do == SKM_DO_FOCUS
                ? static_cast<training_status>((current + 1) % NUM_TRAINING_STATUSES)
                : current ? TRAINING_DISABLED : TRAINING_ENABLED;
            set_training_status(skill, next);
            reset_training();
        }
    }
    refresh();
}

void TouchSkills::close()
{
    if (skills_being_trained() || !trainable_skills())
        done = true;
    else
    {
        show_all = true;
        details = target_mode = false;
        view = SKM_VIEW_TRAINING;
        refresh();
        title->set_text(formatted_string("Train a skill", LIGHTRED));
    }
}

bool TouchSkills::key(int key)
{
    if (key == CK_ESCAPE)
    {
        if (details || target_mode)
        {
            details = target_mode = false;
            refresh();
        }
        else
            close();
        return true;
    }
    if (key == '_' && levels_differ)
    {
        use_base = !use_base;
        refresh();
        return true;
    }
    // Keep the usual letter selection for physical keyboards.
    menu_letter2 letter('9');
    for (const auto &entry : rows)
    {
        if (!entry.control.button->is_visible() || (!details && !can_enable_skill(entry.skill)))
            continue;
        ++letter;
        const int shortcut = letter;
        if (key == shortcut || (shortcut >= 'a' && shortcut <= 'z'
                                && key == shortcut - 'a' + 'A'))
        {
            select(entry.skill, key != shortcut);
            return true;
        }
    }
    return false;
}

void TouchSkills::set_view(skill_menu_state next)
{
    target_mode = false;
    view = next;
    you.skill_menu_view = view;
    refresh();
}

void TouchSkills::choose_view()
{
    bool finished = false;
    auto choices = make_shared<Box>(Widget::VERT, Box::EXPAND_H);
    choices->set_cross_alignment(Widget::STRETCH);
    for (const auto choice : views)
    {
        const touch_skill_button option(touch_skill_view_name(choice), [&, choice] {
            set_view(choice);
            finished = true;
        });
        option.label->set_text(formatted_string(touch_skill_view_name(choice),
                                                choice == view ? YELLOW : LIGHTCYAN));
        choices->add_child(option.button);
    }
    choices->add_child(touch_skill_button("Cancel", [&] { finished = true; }).button);
    choices->on_keydown_event([&](const KeyEvent &event) {
        if (event.key() == CK_ESCAPE)
            return finished = true;
        return false;
    });
    scroller->set_touch_scrolling(false);
    ui::run_layout(make_shared<ui::Popup>(choices), finished);
    scroller->set_touch_scrolling(true);
}

void TouchSkills::toggle_focus()
{
    if (Options.skill_focus != SKM_FOCUS_TOGGLE || distributed)
        return;
    you.skill_menu_do = you.skill_menu_do == SKM_DO_FOCUS ? SKM_DO_PRACTISE : SKM_DO_FOCUS;
    refresh();
}

void TouchSkills::help()
{
    if (details)
    {
        scroller->set_touch_scrolling(false);
        show_skill_menu_help();
        scroller->set_touch_scrolling(true);
        details = false;
    }
    else
    {
        target_mode = false;
        details = true;
    }
    refresh();
}

void TouchSkills::run()
{
    views = {SKM_VIEW_TRAINING, SKM_VIEW_COST};
    if (!distributed)
        views.push_back(SKM_VIEW_TARGETS);
    if (you.wizard)
    {
        views.push_back(SKM_VIEW_PROGRESS);
        views.push_back(SKM_VIEW_POINTS);
    }
    if (find(views.begin(), views.end(), you.skill_menu_view) != views.end())
        view = you.skill_menu_view;
    else if (!you.auto_training)
        view = SKM_VIEW_COST;

    if (Options.skill_focus == SKM_FOCUS_OFF)
        you.skill_menu_do = SKM_DO_PRACTISE;
    else if (Options.skill_focus == SKM_FOCUS_ON || you.skill_menu_do == SKM_NONE)
        you.skill_menu_do = SKM_DO_FOCUS;

    for (skill_type skill = SK_FIRST_SKILL; skill < NUM_SKILLS; ++skill)
    {
        if (!is_invalid_skill(skill) && you.skill(skill, 10) != you.skill(skill, 10, true))
        {
            levels_differ = true;
            use_base = false;
            break;
        }
    }

    auto layout = make_shared<Box>(Widget::VERT, Box::EXPAND_H);
    layout->set_cross_alignment(Widget::STRETCH);
    const auto pair = [&](shared_ptr<Widget> left, shared_ptr<Widget> right) {
        auto header = make_shared<Box>(Widget::HORZ, Box::EXPAND_H);
        header->flex_grow = 0;
        left->expand_h = right->expand_h = true;
        header->add_child(left);
        header->add_child(right);
        layout->add_child(header);
    };

    title->set_wrap_text(true);
    const touch_skill_button close_button("Close", [&] { close(); });
    pair(title, close_button.button);

    const touch_skill_button mode("Auto", [&] {
        if (!distributed)
            _toggle_skill_training_mode();
        refresh();
    });
    const touch_skill_button filter("Known", [&] {
        show_all = !show_all;
        scroller->set_scroll(0);
        refresh();
    });
    mode_label = mode.label;
    filter_label = filter.label;
    mode.button->hotkey = '/';
    filter.button->hotkey = '*';
    pair(mode.button, filter.button);

    const touch_skill_button column("View", [&] { choose_view(); });
    const touch_skill_button help_button("Help", [&] {
        if (details)
        {
            details = false;
            refresh();
        }
        else
            help();
    });
    view_label = column.label;
    help_label = help_button.label;
    pair(column.button, help_button.button);

    const touch_skill_button focus("Tap: Focus", [&] { toggle_focus(); });
    focus_label = focus.label;
    focus.button->set_visible(!distributed && Options.skill_focus == SKM_FOCUS_TOGGLE);
    const touch_skill_button level("Base level", [&] {
        if (levels_differ)
        {
            use_base = !use_base;
            refresh();
        }
    });
    level_label = level.label;
    level.button->set_visible(levels_differ);
    pair(focus.button, level.button);

    const auto set_target = [&] {
        if (distributed)
            return;
        target_mode = !target_mode;
        details = false;
        view = SKM_VIEW_TARGETS;
        refresh();
    };
    const auto clear_targets = [&] {
        if (!distributed && view == SKM_VIEW_TARGETS && !target_mode)
        {
            you.clear_all_training_targets();
            refresh();
        }
    };
    const touch_skill_button target("Set target", set_target);
    const touch_skill_button clear("Clear all", clear_targets);
    target_label = target.label;
    clear.label->set_text(formatted_string("Clear all", LIGHTRED));
    clear_button = clear.button;
    target.button->set_visible(!distributed);
    pair(target.button, clear.button);

    auto list = make_shared<Box>(Widget::VERT, Box::EXPAND_H);
    list->set_cross_alignment(Widget::STRETCH);
    for (int i = 0; i < ndisplayed_skills; ++i)
    {
        const skill_type skill = skill_display_order[i];
        if (is_invalid_skill(skill))
            continue;
        rows.push_back({skill, touch_skill_button("", [this, skill] { select(skill); },
            [this, skill] { inspect(skill); }, [this, skill] { select(skill, true); })});
        list->add_child(rows.back().control.button);
    }
    scroller->set_child(list);
    scroller->expand_v = true;
    layout->add_child(scroller);

    layout->on_hotkey_event([&](const KeyEvent &event) {
        switch (event.key())
        {
        case '=': set_target(); return true;
        case '-':
            if (view != SKM_VIEW_TARGETS || target_mode)
                return false;
            clear_targets();
            return true;
        case '!':
        {
            auto next = find(views.begin(), views.end(), view);
            set_view(next != views.end() && ++next != views.end() ? *next : views.front());
            return true;
        }
        case '?': help(); return true;
        case '|': case '\t':
            if (!distributed)
                toggle_focus();
            return !distributed;
        case CK_ESCAPE: return key(CK_ESCAPE);
        default: return false;
        }
    });
    layout->on_keydown_event([&](const KeyEvent &event) {
        return key(event.key()) || scroller->on_event(event);
    });
    layout->on_mousewheel_event([&](const MouseEvent &event) {
        return scroller->on_event(event);
    });

    refresh();
    ui::run_layout(make_shared<ui::Popup>(layout), done);
    mobile_skill_scroll_region(0, 0, 0, 0);
}

} // namespace
#endif


void skill_menu(int flag)
{
    if (flag & SKMF_EXPERIENCE && !trainable_skills())
    {
        mpr("You feel omnipotent.");
        return;
    }

    unwind_bool xp_gain(crawl_state.simulating_xp_gain, flag & SKMF_EXPERIENCE);

    // notify the player again
    you.received_noskill_warning = false;

#ifdef __ANDROID__
    const auto window = tiles.get_window_size();
    const auto font = tiles.get_crt_font();
    const bool fits_wide = window.x >= window.y
        && window.x >= (SK_MAX_COLS + 4) * (int)font->char_width()
        && window.y >= (SK_ARR_LN + 9) * (int)font->char_height();
    if (!(flag & (SKMF_SPECIAL | SKMF_SIMPLE)) && !fits_wide)
    {
        TouchSkills().run();
        return;
    }
#endif

    bool done = false;
    auto skill_menu_ui = make_shared<UISkillMenu>(flag);
    auto popup = make_shared<ui::Popup>(skill_menu_ui);

    skill_menu_ui->on_keydown_event([&done, &skill_menu_ui](const KeyEvent& ev) {
        const auto keyn = numpad_to_regular(ev.key(), true);

        skill_menu_ui->_expose();

        if (!skm.process_key(keyn))
        {
            switch (keyn)
            {
            case CK_UP:
            case CK_DOWN:
            case CK_LEFT:
            case CK_RIGHT:
                return true;
            case CK_ENTER:
                if (!skm.is_set(SKMF_EXPERIENCE))
                    return true;
            // Fallthrough. In experience mode, you can exit with enter.
            case CK_ESCAPE:
                // Escape cancels help if it is being displayed.
                if (skm.is_set(SKMF_HELP))
                {
                    skm.cancel_help();
                    return true;
                }
                else if (skm.is_set(SKMF_SET_TARGET))
                {
                    skm.cancel_set_target();
                    return true;
                }
            // Fallthrough
            default:
                if (ui::key_exits_popup(keyn, true) && skm.exit())
                    return done = true;
                // Don't exit from !experience on random keys.
                if (!skm.is_set(SKMF_EXPERIENCE) && skm.exit())
                    return done = true;
            }
        }
        else
        {
            vector<MenuItem*> selection = skm.get_selected_items();
            skm.clear_selections();
            // There should only be one selection, otherwise something broke
            if (selection.size() != 1)
                return true;
            int sel_id = selection.at(0)->get_id();
            if (sel_id == SKM_HELP)
                skm.help();
            else if (sel_id == SKM_CLEAR_TARGETS)
                skm.clear_targets();
            else if (sel_id == SKM_SET_TARGET)
                skm.set_target_mode();
            else if (sel_id < 0)
            {
                if (sel_id <= SKM_SWITCH_FIRST)
                    skm.toggle((skill_menu_switch)sel_id);
                else
                    dprf("Unhandled menu switch %d", sel_id);
            }
            else
            {
                skill_type sk = static_cast<skill_type>(sel_id);
                ASSERT(!is_invalid_skill(sk));
                skm.select(sk, keyn);
                skill_menu_ui->_expose();
            }
        }

        return true;
    });

#ifdef USE_TILE_WEB
    // Control this ourself rather than use tiles_crt_popup because we need to
    // tear it down before apply a potion of experience.
    tiles.push_crt_menu("skills");
#endif
    // XXX: this is, in theory, an arbitrary initial height. In practice,
    // there's a bug where an item in the MenuFreeform stays at its original
    // position even after skm.init is called again, crashing when the screen
    // size is actually too small; ideally, the skill menu will get rewritten
    // to use the new ui framework; until then, this fixes the crash.
    skm.init(flag, MIN_LINES);

    // Calling a user lua function here to let players automatically accept
    // the given skill distribution for a potion of experience.
    const bool skip_menu = skm.is_set(SKMF_EXPERIENCE)
        && clua.callbooleanfn(false, "auto_experience", nullptr)
        && skm.exit();

    if (!skip_menu)
        ui::run_layout(std::move(popup), done);

#ifdef USE_TILE_WEB
    // Tear down the menu before applying experience, to stop force mores while
    // applying experience causing weird issues.
    tiles.pop_menu();
#endif

    if (!crawl_state.seen_hups)
        skm.finish_experience(true);
    skm.clear();
}
