#pragma once

// Mobile (Android) touch UI: radial action wheel + bottom quick bar.
// Only compiled on Android; the three call sites in tilesdl.cc are guarded
// with __ANDROID__ so desktop builds are untouched.

#ifdef __ANDROID__

struct wm_event;

// Height in pixels the quick bar occupies at the bottom of the window.
// Layout subtracts it from the message region so text is never covered.
int  mobile_bar_height(int cell);

// Consume one window manager event. Returns true when the event belongs to
// the touch UI and must not reach the regions.
bool mobile_handle_event(const wm_event &ev);

// Injected key sequence, one key per call. Returns 0 when empty.
int mobile_take_key();

// Draw the overlay. Called at the end of TilesFramework::redraw().
void mobile_render(int win_w, int win_h, int cell, bool normal_layer);

#endif
