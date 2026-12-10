// Media remote: shows the track that plays on the computer and controls it.
// A second app for the Waveshare ESP32-C6-Touch-AMOLED-2.16, to live in the
// flash's other app slot next to Clawdmeter (README.md).
//
//   helper/media_remote.py on the computer reads the playing track from the
//   desktop's media players (a browser tab with SoundCloud, for one), sends
//   it here over Bluetooth, and carries out the commands sent back (link.h).
//
//   Touch         the buttons on screen; "Clawdmeter" in the corner or a
//                 sideways swipe goes back
//   Left button   previous track
//   Right button  next track; held 2 s: back to Clawdmeter
//   PWR button    play / pause
//   Serial        `slot`, `slot switch`, `battery`
//
// The top corner shows the battery of the board, from the PMU's gauge. After
// 30 s without a touch, a press or a new track the screen dims and shows the
// idle screen: a picture, the track and its progress. The screen has a look
// for SoundCloud, for YouTube and for Spotify, and takes the one of the
// service that the track plays on (ui.h).
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include "board.h"
#include "link.h"
#include "slot.h"
#include "ui.h"

#define BUF_LINES        20        // 480×20 RGB565 strips: 19 KB each, no PSRAM here
#define BRIGHT           200
#define DIM              50
#define DIM_AFTER_MS     30000UL   // nothing touched or pressed, no new track
#define EXIT_HINT_MS     600UL
#define EXIT_HOLD_MS     2000UL

static bool ui_ready = false;

static NowPlaying now = {};
static uint32_t   now_at = 0;      // millis() when `now` arrived

static uint32_t tick_ms(void) { return millis(); }

static void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px) {
    board_draw(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1, (const uint16_t*)px);
    lv_display_flush_ready(disp);
}

// The CO5300 only takes regions with even edges.
static void round_area_cb(lv_event_t* e) {
    lv_area_t* a = (lv_area_t*)lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static void touch_cb(lv_indev_t*, lv_indev_data_t* data) {
    uint16_t x, y;
    if (board_touch(&x, &y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void lvgl_begin(void) {
    lv_init();
    lv_tick_set_cb(tick_ms);
    const size_t bytes = SCREEN_W * BUF_LINES * 2;
    void* buf1 = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    void* buf2 = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    lv_display_t* disp = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_buffers(disp, buf1, buf2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_add_event_cb(disp, round_area_cb, LV_EVENT_INVALIDATE_AREA, nullptr);
    lv_indev_t* indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_cb);
}

static void activity(void) {
    if (ui_ready) lv_display_trigger_activity(nullptr);
}

// The position runs on between the helper's updates while a track plays.
static int32_t position_now(void) {
    int32_t p = now.position_s;
    if (now.state == PLAY_PLAYING) p += (int32_t)((millis() - now_at) / 1000);
    return p;
}

static void check_link(void) {
    static bool was_connected = false;
    const bool connected = link_connected();
    if (connected != was_connected) {
        was_connected = connected;
        if (!connected) now = {};
        if (ui_ready) ui_set_link(connected);
        activity();
    }

    NowPlaying np;
    if (link_take(&np)) {
        if (strcmp(np.title, now.title) != 0 || np.state != now.state || np.source != now.source) {
            activity();
            Serial.printf("Now: state %d, source %d, \"%s\" by \"%s\", %ld of %ld s\n", (int)np.state,
                          (int)np.source, np.title, np.artist, (long)np.position_s, (long)np.duration_s);
        }
        now = np;
        now_at = millis();
        if (ui_ready) {
            ui_set_track(&now);
            ui_set_progress(position_now(), now.duration_s);
        }
    }

    static uint32_t progress_at = 0;
    if (ui_ready && connected && millis() - progress_at >= 250) {
        progress_at = millis();
        ui_set_progress(position_now(), now.state == PLAY_NONE ? 0 : now.duration_s);
    }
}

static void check_buttons(void) {
    static bool left_was = false;
    const bool left = board_left_down();
    if (left && !left_was) {
        activity();
        link_send('B');
    }
    left_was = left;

    if (board_pwr_clicked()) {
        activity();
        link_send('P');
    }

    // Right: a short press is "next" (sent on release); a 2 s hold goes back
    // to Clawdmeter.
    static bool     right_was = false;
    static bool     spent = false;
    static uint32_t down_at = 0;
    const bool right = board_right_down();
    const uint32_t now_ms = millis();
    if (right && !right_was) {
        down_at = now_ms;
        spent = false;
        activity();
        if (ui_ready) ui_set_hint("");
    }
    if (right && !spent) {
        const uint32_t held = now_ms - down_at;
        if (held >= EXIT_HOLD_MS) {
            spent = true;
            if (!slot_switch() && ui_ready) ui_set_hint("No app in the other slot.");
        } else if (held >= EXIT_HINT_MS && ui_ready) {
            ui_set_hint("Keep holding: back to Clawdmeter");
        }
    }
    if (!right && right_was && !spent) {
        if (now_ms - down_at < EXIT_HINT_MS) link_send('N');
        if (ui_ready) ui_set_hint("");
    }
    right_was = right;
}

static void battery_print(void) {
    const Battery b = board_battery();
    Serial.printf("{\"battery\":%d,\"charging\":%s,\"usb\":%s}\n", b.percent, b.charging ? "true" : "false",
                  b.usb ? "true" : "false");
}

// board_battery() reads the PMU at its own pace; this only passes it on.
static void check_battery(void) {
    static uint32_t checked_at = 0;
    static bool     checked = false;
    if (checked && millis() - checked_at < 500) return;
    checked = true;
    checked_at = millis();
    const Battery b = board_battery();
    ui_set_battery(b.percent, b.charging);
}

static void check_serial(void) {
    static char buf[32];
    static size_t pos = 0;
    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            buf[pos] = '\0';
            pos = 0;
            if (strcmp(buf, "slot") == 0) slot_print();
            else if (strcmp(buf, "battery") == 0) battery_print();
            else if (strcmp(buf, "slot switch") == 0 && !slot_switch()) Serial.println("{\"slot_switch\":false}");
        } else if (pos < sizeof(buf) - 1) {
            buf[pos++] = c;
        }
    }
}

// An AMOLED left bright on one still picture wears unevenly: when idle, dim
// and show the idle screen, which moves. The touch that ends the idle time
// lands on the idle screen, where no button is, so it sends no command.
static void check_idle(void) {
    static uint8_t shown = 0;
    const bool idle = lv_display_get_inactive_time(nullptr) >= DIM_AFTER_MS;
    const uint8_t want = idle ? DIM : BRIGHT;
    if (want != shown) {
        shown = want;
        board_set_brightness(want);
        ui_set_idle(idle);
    }
}

void setup() {
    Serial.begin(115200);
    if (board_begin()) {
        lvgl_begin();
        ui_begin();
        ui_ready = true;
    } else {
        // Still reachable over serial, so `slot switch` can go back.
        Serial.println("Display failed to start");
    }
    link_begin();
    Serial.println("Media remote ready");
}

void loop() {
    if (ui_ready) {
        lv_timer_handler();
        check_idle();
        check_battery();
    }
    check_link();
    check_buttons();
    check_serial();
    delay(5);
}
