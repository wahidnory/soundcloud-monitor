#include "ui.h"
#include "board.h"
#include "slot.h"
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define COL_TEXT   0xFFFFFF
#define COL_DIM    0x8A8A8A
#define COL_BUTTON 0x242424
#define COL_LOW    0xFF4D4D
#define BATTERY_LOW_PCT 15
#define MARGIN     24
#define CONTENT_W  (SCREEN_W - 2 * MARGIN)

// The track box (the service's name, title, artist, progress) and where its
// top edge sits. The name's line is empty for a player that is not known.
#define NAME_H       28
#define TRACK_H      (164 + NAME_H)
#define TRACK_Y      (128 - NAME_H)
#define TRACK_IDLE_Y (224 - NAME_H)   // under the idle picture

// The idle screen's picture sits in a box above the track. It moves while a
// track plays and rests when none does.
#define ART_H         96
#define ART_Y         92
#define ART_NAMED_Y   80   // higher, to leave room for the name's line
#define ART_TICK_MS   50
#define MAX_BARS      9
// The idle screen moves up and down this far, so that no pixel of the AMOLED
// stays lit for hours.
#define DRIFT_PX      24
#define DRIFT_MS      45000
// The tile is taller than that drift, so it also moves sideways, by more
// than its own width.
#define TILE_W        96
#define TILE_H        68
#define TILE_SWAY_PX  144
#define TILE_SWAY_MS  40000
#define COL_TILE_REST 0x3A3A3A

// A row of bars that move while a track plays.
struct Bars {
    int  count;
    int  w, gap;
    int  rest;          // height without a playing track
    int  radius;
    bool from_bottom;   // an equalizer; else the bars grow from the middle line
};
static const Bars WAVE      = { 9, 14, 10, 14, LV_RADIUS_CIRCLE, false };   // rests as dots
static const Bars EQUALIZER = { 5, 22, 10, 8, 5, true };
static const Bars NO_BARS   = { 0, 0, 0, 0, 0, false };

// The look of the screen for each service (Source in link.h).
enum Art { ART_WAVE, ART_EQUALIZER, ART_TILE };
struct Look {
    const char* name;        // on the line above the title
    uint32_t    accent;      // play button, name, hints, idle picture
    uint32_t    on_accent;   // the symbol on the play button
    uint32_t    bar_fill;
    uint32_t    bar_track;
    bool        knob;        // a dot at the position, as on a video's bar
    bool        left;        // text and picture at the left edge, not centred
    bool        one_time;    // "1:03 / 4:01" in place of a time at each end
    Art         art;         // the idle picture
};
static const Look LOOKS[SRC_COUNT] = {
    /* SRC_OTHER      */ { "", 0xFF6600, 0xFFFFFF, 0xFF6600, COL_BUTTON, false, false, false, ART_WAVE },
    /* SRC_SOUNDCLOUD */ { "SoundCloud", 0xFF6600, 0xFFFFFF, 0xFF6600, COL_BUTTON, false, false, false, ART_WAVE },
    /* SRC_YOUTUBE    */ { "YouTube", 0xFF0000, 0xFFFFFF, 0xFF0000, 0x3A3A3A, true, true, true, ART_TILE },
    /* SRC_SPOTIFY    */ { "Spotify", 0x1ED760, 0x000000, 0xFFFFFF, 0x4D4D4D, false, true, false, ART_EQUALIZER },
};

static lv_obj_t* exit_btn;
static lv_obj_t* status_row;
static lv_obj_t* link_label;
static lv_obj_t* battery_label;
static lv_obj_t* track_box;
static lv_obj_t* name_label;
static lv_obj_t* title_label;
static lv_obj_t* artist_label;
static lv_obj_t* bar;
static lv_obj_t* elapsed_label;
static lv_obj_t* length_label;
static lv_obj_t* controls;
static lv_obj_t* play_icon;
static lv_obj_t* hint_label;
static lv_obj_t* art_box;
static lv_obj_t* bar_obj[MAX_BARS];
static lv_obj_t* tile;
static lv_timer_t* art_timer;
static int       bar_h[MAX_BARS];
static uint32_t  art_step = 0;

static const Look* look = nullptr;   // set by apply_look()
static const Bars* bars = &WAVE;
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

// Setting the same text again would restart a scrolling label.
static void set_text(lv_obj_t* label, const char* value) {
    if (strcmp(lv_label_get_text(label), value) != 0) lv_label_set_text(label, value);
}

static void bar_set(int i, int h) {
    if (h == bar_h[i]) return;
    bar_h[i] = h;
    lv_obj_set_height(bar_obj[i], h);
    lv_obj_set_y(bar_obj[i], bars->from_bottom ? ART_H - h : (ART_H - h) / 2);
}

// Each bar follows two sine waves of its own, so the row never repeats in a
// way the eye can see. Without a playing track the bars shrink to their rest
// height.
static void art_tick(lv_timer_t*) {
    // How tall each bar of the waveform can get, in percent of ART_H: highest
    // in the middle. The bars of the equalizer all reach the top.
    static const uint8_t peak_pct[MAX_BARS] = { 44, 66, 84, 95, 100, 95, 84, 66, 44 };
    art_step++;
    for (int i = 0; i < bars->count; i++) {
        int target = bars->rest;
        if (playing) {
            const int32_t a = lv_trigo_sin((int16_t)((art_step * (11 + i % 4 * 4) + i * 67) % 360));
            const int32_t b = lv_trigo_sin((int16_t)((art_step * (6 + i % 3 * 3) + i * 131) % 360));
            const int32_t level = a + b + 2 * 32768;   // 0 to 131070
            const int32_t peak = bars->from_bottom ? ART_H : ART_H * peak_pct[i] / 100;
            target = bars->rest + (int)((peak - bars->rest) * level / 131072);
        }
        // Halfway to the target each tick; even heights stay centred.
        int h = bar_h[i] + (target - bar_h[i]) / 2;
        if (h == bar_h[i]) h = target;
        bar_set(i, h & ~1);
    }
}

static void drift_cb(void*, int32_t y) {
    lv_obj_set_style_translate_y(art_box, y, 0);
    lv_obj_set_style_translate_y(track_box, y, 0);
}

static void sway_cb(void*, int32_t x) {
    lv_obj_set_style_translate_x(tile, x, 0);
}

// The tile has the service's colour while a track plays.
static void show_tile_state(void) {
    lv_obj_set_style_bg_color(tile, lv_color_hex(playing ? look->accent : COL_TILE_REST), 0);
}

// The idle picture of the look: its bars in a row, or the tile.
static void lay_out_art(void) {
    bars = look->art == ART_WAVE ? &WAVE : look->art == ART_EQUALIZER ? &EQUALIZER : &NO_BARS;
    const int row_w = bars->count * (bars->w + bars->gap) - bars->gap;
    const int x0 = look->left ? 0 : (CONTENT_W - row_w) / 2;
    for (int i = 0; i < MAX_BARS; i++) {
        set_hidden(bar_obj[i], i >= bars->count);
        if (i >= bars->count) continue;
        lv_obj_set_width(bar_obj[i], bars->w);
        lv_obj_set_x(bar_obj[i], x0 + i * (bars->w + bars->gap));
        lv_obj_set_style_radius(bar_obj[i], bars->radius, 0);
        lv_obj_set_style_bg_color(bar_obj[i], lv_color_hex(look->accent), 0);
        bar_h[i] = -1;   // the bar's place changed with its row
        bar_set(i, bars->rest);
    }
    set_hidden(tile, look->art != ART_TILE);
    lv_obj_set_x(tile, look->left ? 0 : (CONTENT_W - TILE_W - TILE_SWAY_PX) / 2);
    show_tile_state();
    lv_obj_set_y(art_box, look->name[0] ? ART_NAMED_Y : ART_Y);
}

static void show_bottom_line(void) {
    if (hint[0]) {
        lv_obj_set_style_text_color(hint_label, lv_color_hex(look->accent), 0);
        lv_label_set_text(hint_label, hint);
    } else if (link_up && volume >= 0) {
        lv_obj_set_style_text_color(hint_label, lv_color_hex(COL_DIM), 0);
        lv_label_set_text_fmt(hint_label, "Volume %d%%", volume);
    } else {
        lv_label_set_text(hint_label, "");
    }
}

// Colours, alignment and idle picture of the service that the track plays on.
static void apply_look(Source source) {
    const Look* next = &LOOKS[source < SRC_COUNT ? source : SRC_OTHER];
    if (next == look) return;
    look = next;
    const lv_text_align_t align = look->left ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER;
    lv_label_set_text(name_label, look->name);
    lv_obj_set_style_text_color(name_label, lv_color_hex(look->accent), 0);
    lv_obj_set_style_text_align(name_label, align, 0);
    lv_obj_set_style_text_align(title_label, align, 0);
    lv_obj_set_style_text_align(artist_label, align, 0);
    lv_obj_set_style_bg_color(lv_obj_get_parent(play_icon), lv_color_hex(look->accent), 0);
    lv_obj_set_style_text_color(play_icon, lv_color_hex(look->on_accent), 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(look->bar_track), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(look->bar_fill), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(look->bar_fill), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(bar, look->knob ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_KNOB);
    lay_out_art();
    show_bottom_line();
}

void ui_begin(void) {
    lv_display_t* disp = lv_display_get_default();
    lv_display_set_theme(disp, lv_theme_default_init(disp, lv_color_hex(LOOKS[SRC_OTHER].accent),
                                                     lv_color_hex(COL_DIM), true, &lv_font_montserrat_20));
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
    lv_obj_set_size(track_box, SCREEN_W, TRACK_H);   // the full width: the bar's knob goes past the bar's ends
    lv_obj_remove_flag(track_box, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_align(track_box, LV_ALIGN_TOP_MID, 0, TRACK_Y);

    name_label = text(track_box, &lv_font_montserrat_20, COL_TEXT);
    lv_obj_set_width(name_label, CONTENT_W);
    lv_obj_align(name_label, LV_ALIGN_TOP_MID, 0, 0);

    title_label = text(track_box, &lv_font_montserrat_32, COL_TEXT);
    lv_obj_set_width(title_label, CONTENT_W);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, NAME_H);

    artist_label = text(track_box, &lv_font_montserrat_24, COL_DIM);
    lv_obj_set_size(artist_label, CONTENT_W, lv_font_get_line_height(&lv_font_montserrat_24));   // one line
    lv_label_set_long_mode(artist_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(artist_label, LV_ALIGN_TOP_MID, 0, NAME_H + 52);

    // A slider that takes no touch: a bar that can show a knob.
    bar = lv_slider_create(track_box);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(bar, CONTENT_W, 8);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, NAME_H + 116);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bar, 5, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(bar, 0, LV_PART_KNOB);

    elapsed_label = text(track_box, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(elapsed_label, LV_ALIGN_TOP_LEFT, MARGIN, NAME_H + 134);
    length_label = text(track_box, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(length_label, LV_ALIGN_TOP_RIGHT, -MARGIN, NAME_H + 134);

    // The controls, spread over one row.
    controls = lv_obj_create(scr);
    lv_obj_remove_style_all(controls);
    lv_obj_set_size(controls, CONTENT_W, 112);
    lv_obj_align(controls, LV_ALIGN_TOP_MID, 0, 312);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    round_button(controls, 60, &lv_font_montserrat_24, LV_SYMBOL_MINUS, COL_BUTTON, '-');
    round_button(controls, 84, &lv_font_montserrat_32, LV_SYMBOL_PREV, COL_BUTTON, 'B');
    play_icon = round_button(controls, 108, &lv_font_montserrat_40, LV_SYMBOL_PLAY, COL_BUTTON, 'P');
    round_button(controls, 84, &lv_font_montserrat_32, LV_SYMBOL_NEXT, COL_BUTTON, 'N');
    round_button(controls, 60, &lv_font_montserrat_24, LV_SYMBOL_PLUS, COL_BUTTON, '+');

    hint_label = text(scr, &lv_font_montserrat_20, COL_DIM);
    lv_obj_align(hint_label, LV_ALIGN_BOTTOM_MID, 0, -MARGIN);

    // The idle screen's picture, hidden until ui_set_idle(true): the bars and
    // the tile, of which lay_out_art() shows what the look uses.
    art_box = lv_obj_create(scr);
    lv_obj_remove_style_all(art_box);
    lv_obj_set_size(art_box, CONTENT_W, ART_H);
    lv_obj_remove_flag(art_box, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_align(art_box, LV_ALIGN_TOP_MID, 0, ART_Y);
    lv_obj_add_flag(art_box, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < MAX_BARS; i++) {
        bar_obj[i] = lv_obj_create(art_box);
        lv_obj_remove_style_all(bar_obj[i]);
        lv_obj_set_style_bg_opa(bar_obj[i], LV_OPA_COVER, 0);
    }
    // A rounded tile with a play triangle, for a video.
    tile = lv_obj_create(art_box);
    lv_obj_remove_style_all(tile);
    lv_obj_set_size(tile, TILE_W, TILE_H);
    lv_obj_set_y(tile, (ART_H - TILE_H) / 2);
    lv_obj_set_style_radius(tile, 20, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_remove_flag(tile, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_t* triangle = text(tile, &lv_font_montserrat_32, COL_TEXT);
    lv_label_set_text(triangle, LV_SYMBOL_PLAY);
    lv_obj_align(triangle, LV_ALIGN_CENTER, 2, 0);
    art_timer = lv_timer_create(art_tick, ART_TICK_MS, nullptr);
    lv_timer_pause(art_timer);

    apply_look(SRC_OTHER);
    ui_set_link(false);
}

// Moves `obj` between two values for as long as the idle screen shows.
static void back_and_forth(lv_obj_t* obj, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms) {
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_exec_cb(&anim, cb);
    lv_anim_set_values(&anim, from, to);
    lv_anim_set_duration(&anim, ms);
    lv_anim_set_reverse_duration(&anim, ms);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&anim);
}

void ui_set_idle(bool idle) {
    if (idle == idle_shown) return;
    idle_shown = idle;
    set_hidden(exit_btn, idle);
    set_hidden(status_row, idle);
    set_hidden(controls, idle);
    set_hidden(hint_label, idle);
    set_hidden(art_box, !idle);
    lv_obj_set_y(track_box, idle ? TRACK_IDLE_Y : TRACK_Y);
    if (idle) {
        for (int i = 0; i < bars->count; i++) bar_set(i, bars->rest);   // the bars grow from rest
        lv_timer_resume(art_timer);
        back_and_forth(art_box, drift_cb, -DRIFT_PX, DRIFT_PX, DRIFT_MS);
        back_and_forth(tile, sway_cb, 0, TILE_SWAY_PX, TILE_SWAY_MS);
    } else {
        lv_timer_pause(art_timer);
        lv_anim_delete(art_box, drift_cb);
        lv_anim_delete(tile, sway_cb);
        drift_cb(nullptr, 0);
        sway_cb(nullptr, 0);
    }
}

void ui_set_link(bool connected) {
    link_up = connected;
    lv_label_set_text(link_label, connected ? LV_SYMBOL_BLUETOOTH " Connected" : LV_SYMBOL_BLUETOOTH " Waiting");
    if (!connected) {
        apply_look(SRC_OTHER);
        lv_label_set_text(title_label, "Waiting for the computer");
        lv_label_set_text(artist_label, "Start media_remote.py there");
        lv_label_set_text(play_icon, LV_SYMBOL_PLAY);
        playing = false;
        show_tile_state();
        ui_set_progress(0, 0);
    }
    show_bottom_line();
}

void ui_set_track(const NowPlaying* np) {
    const bool nothing = np->state == PLAY_NONE;
    const char* title = nothing ? "Nothing is playing" : np->title[0] ? np->title : "Unknown track";
    const char* artist = nothing ? "Start a track on the computer" : np->artist;
    apply_look(nothing ? SRC_OTHER : np->source);
    set_text(title_label, title);
    set_text(artist_label, artist);
    playing = np->state == PLAY_PLAYING;
    show_tile_state();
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
    char elapsed[16], length[16];
    format_time(elapsed, sizeof(elapsed), position_s);
    format_time(length, sizeof(length), duration_s);
    if (look->one_time) {
        char both[40];
        snprintf(both, sizeof(both), "%s / %s", elapsed, length);
        set_text(elapsed_label, both);
        set_text(length_label, "");
    } else {
        set_text(elapsed_label, elapsed);
        set_text(length_label, length);
    }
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
