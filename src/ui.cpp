#include "ui.h"
#include "board.h"
#include "slot.h"
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define COL_ACCENT 0xFF6600
#define COL_TEXT   0xFFFFFF
#define COL_DIM    0x8A8A8A
#define COL_BUTTON 0x242424
#define COL_LOW    0xFF4D4D
#define BATTERY_LOW_PCT 15
#define MARGIN     24
#define CONTENT_W  (SCREEN_W - 2 * MARGIN)

// The track box (title, artist, progress) and where its top edge sits.
#define TRACK_H      164
#define TRACK_Y      128
#define TRACK_IDLE_Y 224   // under the waveform, the two centred on the screen

// The idle screen's waveform: a row of round bars that move while a track
// plays and rest as dots when none does.
#define WAVE_BARS     9
#define WAVE_BAR_W    14
#define WAVE_GAP      10
#define WAVE_W        (WAVE_BARS * WAVE_BAR_W + (WAVE_BARS - 1) * WAVE_GAP)
#define WAVE_H        96
#define WAVE_Y        92
#define WAVE_TICK_MS  50
// The idle screen moves up and down this far, so that no pixel of the AMOLED
// stays lit for hours.
#define DRIFT_PX      24
#define DRIFT_MS      45000

static lv_obj_t* exit_btn;
static lv_obj_t* status_row;
static lv_obj_t* link_label;
static lv_obj_t* battery_label;
static lv_obj_t* track_box;
static lv_obj_t* title_label;
static lv_obj_t* artist_label;
static lv_obj_t* bar;
static lv_obj_t* elapsed_label;
static lv_obj_t* length_label;
static lv_obj_t* controls;
static lv_obj_t* play_icon;
static lv_obj_t* hint_label;
static lv_obj_t* wave;
static lv_obj_t* wave_bar[WAVE_BARS];
static lv_timer_t* wave_timer;
static int       wave_h[WAVE_BARS];
static uint32_t  wave_step = 0;

static bool idle_shown = false;
static bool playing = false;
static bool link_up = false;
static int  volume = -1;
static char hint[48] = "";

static void on_command(lv_event_t* e) {
    link_send((char)(intptr_t)lv_event_get_user_data(e));
}

static void on_exit(lv_event_t*) {
    if (!slot_switch()) ui_set_hint("No app in the other slot.");
}

// A sideways swipe goes back too, as it came from Clawdmeter.
static void on_gesture(lv_event_t*) {
    lv_indev_t* indev = lv_indev_active();
    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return;
    lv_indev_wait_release(indev);   // the stroke is not also a tap on a button
    on_exit(nullptr);
}

static lv_obj_t* text(lv_obj_t* parent, const lv_font_t* font, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text(label, "");
    return label;
}

// A round button with one symbol; returns the symbol's label.
static lv_obj_t* round_button(lv_obj_t* parent, int size, const lv_font_t* font, const char* symbol,
                              uint32_t bg, char command) {
    lv_obj_t* btn = lv_button_create(parent);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, on_command, LV_EVENT_CLICKED, (void*)(intptr_t)command);
    lv_obj_t* icon = text(btn, font, COL_TEXT);
    lv_label_set_text(icon, symbol);
    lv_obj_center(icon);
    return icon;
}

static void format_time(char* out, size_t n, int32_t s) {
    if (s < 0) s = 0;
    if (s >= 3600) snprintf(out, n, "%ld:%02ld:%02ld", (long)(s / 3600), (long)((s / 60) % 60), (long)(s % 60));
    else           snprintf(out, n, "%ld:%02ld", (long)(s / 60), (long)(s % 60));
}

static void set_hidden(lv_obj_t* obj, bool hidden) {
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void wave_set(int i, int h) {
    if (h == wave_h[i]) return;
    wave_h[i] = h;
    lv_obj_set_height(wave_bar[i], h);
    lv_obj_set_y(wave_bar[i], (WAVE_H - h) / 2);
}

// Each bar follows two sine waves of its own, so the row never repeats in a
// way the eye can see. Without a playing track the bars shrink to dots.
static void wave_tick(lv_timer_t*) {
    // How tall each bar can get, in percent of WAVE_H: highest in the middle.
    static const uint8_t peak_pct[WAVE_BARS] = { 44, 66, 84, 95, 100, 95, 84, 66, 44 };
    wave_step++;
    for (int i = 0; i < WAVE_BARS; i++) {
        int target = WAVE_BAR_W;
        if (playing) {
            const int32_t a = lv_trigo_sin((int16_t)((wave_step * (11 + i % 4 * 4) + i * 67) % 360));
            const int32_t b = lv_trigo_sin((int16_t)((wave_step * (6 + i % 3 * 3) + i * 131) % 360));
            const int32_t level = a + b + 2 * 32768;   // 0 to 131070
            const int32_t peak = WAVE_H * peak_pct[i] / 100;
            target = WAVE_BAR_W + (int)((peak - WAVE_BAR_W) * level / 131072);
        }
        // Halfway to the target each tick; even heights stay centred.
        int h = wave_h[i] + (target - wave_h[i]) / 2;
        if (h == wave_h[i]) h = target;
        wave_set(i, h & ~1);
    }
}

static void drift_cb(void*, int32_t y) {
    lv_obj_set_style_translate_y(wave, y, 0);
    lv_obj_set_style_translate_y(track_box, y, 0);
}

static void show_bottom_line(void) {
    if (hint[0]) {
        lv_obj_set_style_text_color(hint_label, lv_color_hex(COL_ACCENT), 0);
        lv_label_set_text(hint_label, hint);
    } else if (link_up && volume >= 0) {
        lv_obj_set_style_text_color(hint_label, lv_color_hex(COL_DIM), 0);
        lv_label_set_text_fmt(hint_label, "Volume %d%%", volume);
    } else {
        lv_label_set_text(hint_label, "");
    }
}

void ui_begin(void) {
    lv_display_t* disp = lv_display_get_default();
    lv_display_set_theme(disp, lv_theme_default_init(disp, lv_color_hex(COL_ACCENT), lv_color_hex(COL_DIM), true,
                                                     &lv_font_montserrat_20));
    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, on_gesture, LV_EVENT_GESTURE, nullptr);

    // Top row: the way back, then the link to the computer and the battery.
    exit_btn = lv_button_create(scr);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(COL_BUTTON), 0);
    lv_obj_set_style_shadow_width(exit_btn, 0, 0);
    lv_obj_set_style_radius(exit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(exit_btn, 18, 0);
    lv_obj_set_style_pad_ver(exit_btn, 10, 0);
    lv_obj_align(exit_btn, LV_ALIGN_TOP_LEFT, MARGIN, MARGIN);
    lv_obj_add_event_cb(exit_btn, on_exit, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* exit_text = text(exit_btn, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(exit_text, LV_SYMBOL_LEFT "  Clawdmeter");

    // The two sit in a row that hugs the right edge, so the link moves over
    // when the battery shows and back when it does not.
    status_row = lv_obj_create(scr);
    lv_obj_remove_style_all(status_row);
    lv_obj_set_size(status_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(status_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_row, 14, 0);
    lv_obj_remove_flag(status_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(status_row, LV_ALIGN_TOP_RIGHT, -MARGIN, MARGIN + 10);
    link_label = text(status_row, &lv_font_montserrat_20, COL_DIM);
    battery_label = text(status_row, &lv_font_montserrat_20, COL_DIM);
    lv_obj_add_flag(battery_label, LV_OBJ_FLAG_HIDDEN);

    // The track, in a box of its own that the idle screen moves. A long title
    // scrolls; a long artist ends in dots.
    track_box = lv_obj_create(scr);
    lv_obj_remove_style_all(track_box);
    lv_obj_set_size(track_box, CONTENT_W, TRACK_H);
    lv_obj_remove_flag(track_box, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_align(track_box, LV_ALIGN_TOP_MID, 0, TRACK_Y);

    title_label = text(track_box, &lv_font_montserrat_32, COL_TEXT);
    lv_obj_set_width(title_label, CONTENT_W);
    lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, 0);

    artist_label = text(track_box, &lv_font_montserrat_24, COL_DIM);
    lv_obj_set_size(artist_label, CONTENT_W, lv_font_get_line_height(&lv_font_montserrat_24));   // one line
    lv_obj_set_style_text_align(artist_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(artist_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(artist_label, LV_ALIGN_TOP_MID, 0, 52);

    bar = lv_bar_create(track_box);
    lv_obj_set_size(bar, CONTENT_W, 8);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 116);
    lv_obj_set_style_bg_color(bar, lv_color_hex(COL_BUTTON), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);

    elapsed_label = text(track_box, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(elapsed_label, LV_ALIGN_TOP_LEFT, 0, 134);
    length_label = text(track_box, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(length_label, LV_ALIGN_TOP_RIGHT, 0, 134);

    // The controls, spread over one row.
    controls = lv_obj_create(scr);
    lv_obj_remove_style_all(controls);
    lv_obj_set_size(controls, CONTENT_W, 112);
    lv_obj_align(controls, LV_ALIGN_TOP_MID, 0, 312);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    round_button(controls, 60, &lv_font_montserrat_24, LV_SYMBOL_MINUS, COL_BUTTON, '-');
    round_button(controls, 84, &lv_font_montserrat_32, LV_SYMBOL_PREV, COL_BUTTON, 'B');
    play_icon = round_button(controls, 108, &lv_font_montserrat_40, LV_SYMBOL_PLAY, COL_ACCENT, 'P');
    round_button(controls, 84, &lv_font_montserrat_32, LV_SYMBOL_NEXT, COL_BUTTON, 'N');
    round_button(controls, 60, &lv_font_montserrat_24, LV_SYMBOL_PLUS, COL_BUTTON, '+');

    hint_label = text(scr, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(hint_label, LV_ALIGN_BOTTOM_MID, 0, -MARGIN);

    // The idle screen's waveform, hidden until ui_set_idle(true).
    wave = lv_obj_create(scr);
    lv_obj_remove_style_all(wave);
    lv_obj_set_size(wave, WAVE_W, WAVE_H);
    lv_obj_remove_flag(wave, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_align(wave, LV_ALIGN_TOP_MID, 0, WAVE_Y);
    lv_obj_add_flag(wave, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < WAVE_BARS; i++) {
        wave_bar[i] = lv_obj_create(wave);
        lv_obj_remove_style_all(wave_bar[i]);
        lv_obj_set_style_radius(wave_bar[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(wave_bar[i], lv_color_hex(COL_ACCENT), 0);
        lv_obj_set_style_bg_opa(wave_bar[i], LV_OPA_COVER, 0);
        lv_obj_set_width(wave_bar[i], WAVE_BAR_W);
        lv_obj_set_x(wave_bar[i], i * (WAVE_BAR_W + WAVE_GAP));
        wave_set(i, WAVE_BAR_W);
    }
    wave_timer = lv_timer_create(wave_tick, WAVE_TICK_MS, nullptr);
    lv_timer_pause(wave_timer);

    ui_set_link(false);
}

void ui_set_idle(bool idle) {
    if (idle == idle_shown) return;
    idle_shown = idle;
    set_hidden(exit_btn, idle);
    set_hidden(status_row, idle);
    set_hidden(controls, idle);
    set_hidden(hint_label, idle);
    set_hidden(wave, !idle);
    lv_obj_set_y(track_box, idle ? TRACK_IDLE_Y : TRACK_Y);
    if (idle) {
        for (int i = 0; i < WAVE_BARS; i++) wave_set(i, WAVE_BAR_W);   // the bars grow from dots
        lv_timer_resume(wave_timer);
        lv_anim_t drift;
        lv_anim_init(&drift);
        lv_anim_set_var(&drift, wave);
        lv_anim_set_exec_cb(&drift, drift_cb);
        lv_anim_set_values(&drift, -DRIFT_PX, DRIFT_PX);
        lv_anim_set_duration(&drift, DRIFT_MS);
        lv_anim_set_reverse_duration(&drift, DRIFT_MS);
        lv_anim_set_repeat_count(&drift, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&drift);
    } else {
        lv_timer_pause(wave_timer);
        lv_anim_delete(wave, drift_cb);
        drift_cb(nullptr, 0);
    }
}

void ui_set_link(bool connected) {
    link_up = connected;
    lv_label_set_text(link_label, connected ? LV_SYMBOL_BLUETOOTH " Connected" : LV_SYMBOL_BLUETOOTH " Waiting");
    if (!connected) {
        lv_label_set_text(title_label, "Waiting for the computer");
        lv_label_set_text(artist_label, "Start media_remote.py there");
        lv_label_set_text(play_icon, LV_SYMBOL_PLAY);
        playing = false;
        ui_set_progress(0, 0);
    }
    show_bottom_line();
}

void ui_set_track(const NowPlaying* np) {
    const bool nothing = np->state == PLAY_NONE;
    const char* title = nothing ? "Nothing is playing" : np->title[0] ? np->title : "Unknown track";
    const char* artist = nothing ? "Start a track on the computer" : np->artist;
    // Setting the same text again would restart a scrolling title.
    if (strcmp(lv_label_get_text(title_label), title) != 0) lv_label_set_text(title_label, title);
    if (strcmp(lv_label_get_text(artist_label), artist) != 0) lv_label_set_text(artist_label, artist);
    playing = np->state == PLAY_PLAYING;
    lv_label_set_text(play_icon, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    volume = np->volume;
    show_bottom_line();
}

void ui_set_progress(int32_t position_s, int32_t duration_s) {
    if (duration_s <= 0) {
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(elapsed_label, "");
        lv_label_set_text(length_label, "");
        return;
    }
    if (position_s > duration_s) position_s = duration_s;
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
    lv_bar_set_range(bar, 0, duration_s);
    lv_bar_set_value(bar, position_s, LV_ANIM_OFF);
    char buf[16];
    format_time(buf, sizeof(buf), position_s);
    if (strcmp(lv_label_get_text(elapsed_label), buf) != 0) lv_label_set_text(elapsed_label, buf);
    format_time(buf, sizeof(buf), duration_s);
    if (strcmp(lv_label_get_text(length_label), buf) != 0) lv_label_set_text(length_label, buf);
}

void ui_set_battery(int percent, bool charging) {
    static int  shown_percent = -2;
    static bool shown_charging = false;
    if (percent == shown_percent && charging == shown_charging) return;
    shown_percent = percent;
    shown_charging = charging;
    if (percent < 0) {
        lv_obj_add_flag(battery_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (percent > 100) percent = 100;
    const char* cell = percent >= 88 ? LV_SYMBOL_BATTERY_FULL
                     : percent >= 63 ? LV_SYMBOL_BATTERY_3
                     : percent >= 38 ? LV_SYMBOL_BATTERY_2
                     : percent >= 13 ? LV_SYMBOL_BATTERY_1
                                     : LV_SYMBOL_BATTERY_EMPTY;
    // While it charges, a bolt takes the place of the cell: the top row has
    // no room for both next to "Connected" and "100%".
    const bool low = percent <= BATTERY_LOW_PCT && !charging;
    lv_obj_set_style_text_color(battery_label, lv_color_hex(low ? COL_LOW : COL_DIM), 0);
    lv_label_set_text_fmt(battery_label, "%s %d%%", charging ? LV_SYMBOL_CHARGE : cell, percent);
    lv_obj_remove_flag(battery_label, LV_OBJ_FLAG_HIDDEN);
}

void ui_set_hint(const char* text_) {
    if (strcmp(hint, text_) == 0) return;
    strlcpy(hint, text_, sizeof(hint));
    show_bottom_line();
}
