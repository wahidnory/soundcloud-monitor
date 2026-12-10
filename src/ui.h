#pragma once
// The one screen: track title and artist, a progress bar, and touch buttons
// for volume, previous, play/pause and next. A tap sends its command through
// link.h; the button in the top corner goes back to Clawdmeter (slot.h). The
// other top corner has the link to the computer and the battery.
//
// The screen has a look for each service that link.h knows (Source): the
// colours, the side the text starts from, the progress bar and the idle
// picture. ui_set_track() takes the look of the track's service.
//
// While idle the screen shows only a picture, the track and its progress.
// The picture moves while a track plays.
#include "link.h"

// Builds the screen on the default LVGL display.
void ui_begin(void);

void ui_set_link(bool connected);
void ui_set_idle(bool idle);                                  // the idle screen in place of the controls
void ui_set_track(const NowPlaying* np);                      // title, artist, state, volume, the look
void ui_set_progress(int32_t position_s, int32_t duration_s); // duration 0 hides the bar
void ui_set_hint(const char* text);                           // "" shows the volume again
void ui_set_battery(int percent, bool charging);              // percent < 0: no battery, nothing shown
