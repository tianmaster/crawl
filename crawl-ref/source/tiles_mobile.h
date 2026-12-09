#pragma once

#ifdef __ANDROID__

struct wm_event;

int mobile_bar_height(int width, int height, int cell);
void mobile_layout(int width, int height, int cell, int icon_tile, int bar_height);
void mobile_render(bool visible, int player_x, int player_y);
bool mobile_is_gesture_event(const wm_event &event);
bool mobile_handle_event(const wm_event &event, int &key, bool &dirty);
bool mobile_cancel_gesture();
void mobile_skill_scroll_region(int x, int y, int w, int h);

// Route overlay actions only while the game is waiting for a dungeon command.
class mobile_input
{
public:
    explicit mobile_input(bool enabled);
    ~mobile_input();

private:
    bool previous;
};

#endif
