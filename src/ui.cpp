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

static lv_obj_t* status_row;
static lv_obj_t* link_label;
static lv_obj_t* battery_label;
static lv_obj_t* title_label;
static lv_obj_t* artist_label;
static lv_obj_t* bar;
static lv_obj_t* elapsed_label;
static lv_obj_t* length_label;
static lv_obj_t* play_icon;
static lv_obj_t* hint_label;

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
    lv_obj_t* exit_btn = lv_button_create(scr);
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

    // The track. A long title scrolls; a long artist ends in dots.
    title_label = text(scr, &lv_font_montserrat_32, COL_TEXT);
    lv_obj_set_width(title_label, CONTENT_W);
    lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, 128);

    artist_label = text(scr, &lv_font_montserrat_24, COL_DIM);
    lv_obj_set_size(artist_label, CONTENT_W, lv_font_get_line_height(&lv_font_montserrat_24));   // one line
    lv_obj_set_style_text_align(artist_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(artist_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(artist_label, LV_ALIGN_TOP_MID, 0, 180);

    bar = lv_bar_create(scr);
    lv_obj_set_size(bar, CONTENT_W, 8);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 244);
    lv_obj_set_style_bg_color(bar, lv_color_hex(COL_BUTTON), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);

    elapsed_label = text(scr, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(elapsed_label, LV_ALIGN_TOP_LEFT, MARGIN, 262);
    length_label = text(scr, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(length_label, LV_ALIGN_TOP_RIGHT, -MARGIN, 262);

    // The controls, spread over one row.
    lv_obj_t* row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, CONTENT_W, 112);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 312);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    round_button(row, 60, &lv_font_montserrat_24, LV_SYMBOL_MINUS, COL_BUTTON, '-');
    round_button(row, 84, &lv_font_montserrat_32, LV_SYMBOL_PREV, COL_BUTTON, 'B');
    play_icon = round_button(row, 108, &lv_font_montserrat_40, LV_SYMBOL_PLAY, COL_ACCENT, 'P');
    round_button(row, 84, &lv_font_montserrat_32, LV_SYMBOL_NEXT, COL_BUTTON, 'N');
    round_button(row, 60, &lv_font_montserrat_24, LV_SYMBOL_PLUS, COL_BUTTON, '+');

    hint_label = text(scr, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(hint_label, LV_ALIGN_BOTTOM_MID, 0, -MARGIN);

    ui_set_link(false);
}

void ui_set_link(bool connected) {
    link_up = connected;
    lv_label_set_text(link_label, connected ? LV_SYMBOL_BLUETOOTH " Connected" : LV_SYMBOL_BLUETOOTH " Waiting");
    if (!connected) {
        lv_label_set_text(title_label, "Waiting for the computer");
        lv_label_set_text(artist_label, "Start media_remote.py there");
        lv_label_set_text(play_icon, LV_SYMBOL_PLAY);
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
    lv_label_set_text(play_icon, np->state == PLAY_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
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
