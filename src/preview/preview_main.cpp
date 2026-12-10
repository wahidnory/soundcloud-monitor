// Renders the screen on the computer, without a board: builds ui.cpp against
// LVGL for the host, draws a few states into memory and writes each as a
// 480×480 PPM image.
//
//   pio run -e preview
//   .pio/build/preview/program <output folder>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#include "../board.h"
#include "../slot.h"
#include "../ui.h"

static uint16_t frame[SCREEN_W * SCREEN_H];
static uint32_t clock_ms = 0;

// The parts of the app that ui.cpp calls and that need a board.
void link_send(char) {}
bool slot_switch(void) { return false; }

static uint32_t tick_cb(void) { return clock_ms; }

static void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px) {
    const int32_t w = area->x2 - area->x1 + 1;
    const uint16_t* src = (const uint16_t*)px;
    for (int32_t y = area->y1; y <= area->y2; y++, src += w)
        memcpy(&frame[y * SCREEN_W + area->x1], src, (size_t)w * 2);
    lv_display_flush_ready(disp);
}

static void run_ms(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 16) {
        clock_ms += 16;
        lv_timer_handler();
    }
}

static void save(const char* dir, const char* name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE* f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        const uint16_t c = frame[i];
        const uint8_t rgb[3] = { (uint8_t)(((c >> 11) & 0x1F) * 255 / 31), (uint8_t)(((c >> 5) & 0x3F) * 255 / 63),
                                 (uint8_t)((c & 0x1F) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("%s\n", path);
}

static NowPlaying track(const char* title, const char* artist, PlayState state, int32_t pos, int32_t dur, int vol,
                        Source source = SRC_OTHER) {
    NowPlaying np = {};
    np.source = source;
    snprintf(np.title, sizeof(np.title), "%s", title);
    snprintf(np.artist, sizeof(np.artist), "%s", artist);
    np.state = state;
    np.position_s = pos;
    np.duration_s = dur;
    np.volume = vol;
    return np;
}

static void show(const NowPlaying& np) {
    ui_set_track(&np);
    ui_set_progress(np.position_s, np.state == PLAY_NONE ? 0 : np.duration_s);
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";

    lv_init();
    lv_tick_set_cb(tick_cb);
    static uint16_t buf1[SCREEN_W * 20], buf2[SCREEN_W * 20];
    lv_display_t* disp = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_buffers(disp, buf1, buf2, sizeof(buf1), LV_DISPLAY_RENDER_MODE_PARTIAL);

    ui_begin();
    run_ms(200);
    save(dir, "1-waiting");            // no battery connected: nothing in the corner

    ui_set_link(true);
    ui_set_battery(72, false);
    show(track("Midnight Drive", "Nora Vale", PLAY_PLAYING, 63, 241, 55));
    run_ms(200);
    save(dir, "2-playing");

    ui_set_battery(100, true);
    show(track("Sunday Sessions Vol. 12: Deep House and Disco Edits (Live at the Harbour)",
               "A Rather Long Collective Name feat. Several Guests", PLAY_PAUSED, 3725, 7260, 100));
    run_ms(200);
    save(dir, "3-paused-long");
    run_ms(4000);
    save(dir, "4-paused-long-scrolled");

    ui_set_battery(100, false);        // the widest top row
    ui_set_hint("Keep holding: back to Clawdmeter");
    run_ms(200);
    save(dir, "5-hold-hint");
    ui_set_hint("");

    ui_set_battery(9, false);
    show(track("", "", PLAY_NONE, 0, 0, -1));
    run_ms(200);
    save(dir, "6-nothing-playing");

    ui_set_link(false);
    ui_set_battery(41, true);
    run_ms(200);
    save(dir, "7-waiting-charging");

    // The idle screen: the bars move while a track plays and rest as dots
    // when none does. Two frames of each show the motion and the slow drift.
    ui_set_link(true);
    show(track("Midnight Drive", "Nora Vale", PLAY_PLAYING, 63, 241, 55));
    ui_set_idle(true);
    run_ms(1000);
    save(dir, "8-idle-playing");
    run_ms(400);
    save(dir, "9-idle-playing-later");
    show(track("Midnight Drive", "Nora Vale", PLAY_PAUSED, 64, 241, 55));
    run_ms(1000);
    save(dir, "10-idle-paused");
    run_ms(45000);
    save(dir, "11-idle-paused-drifted");
    ui_set_idle(false);
    run_ms(200);
    save(dir, "12-awake-again");

    // The look of each service, awake and idle.
    ui_set_battery(72, false);
    show(track("Midnight Drive", "Nora Vale", PLAY_PLAYING, 63, 241, 55, SRC_SOUNDCLOUD));
    run_ms(200);
    save(dir, "13-soundcloud");
    ui_set_idle(true);
    run_ms(1000);
    save(dir, "14-soundcloud-idle");
    ui_set_idle(false);

    show(track("How a Tape Machine Glues a Mix Together, Explained in Ten Minutes", "Studio Notes", PLAY_PLAYING, 187,
               612, 55, SRC_YOUTUBE));
    run_ms(200);
    save(dir, "15-youtube");
    show(track("Short clip", "Studio Notes", PLAY_PAUSED, 0, 42, 55, SRC_YOUTUBE));   // the knob at the bar's start
    run_ms(200);
    save(dir, "16-youtube-start");
    show(track("Short clip", "Studio Notes", PLAY_PAUSED, 42, 42, 55, SRC_YOUTUBE));
    run_ms(200);
    save(dir, "16-youtube-end");
    show(track("How a Tape Machine Glues a Mix Together, Explained in Ten Minutes", "Studio Notes", PLAY_PLAYING, 187,
               612, 55, SRC_YOUTUBE));
    ui_set_idle(true);
    run_ms(1000);
    save(dir, "17-youtube-idle");
    show(track("How a Tape Machine Glues a Mix Together, Explained in Ten Minutes", "Studio Notes", PLAY_PAUSED, 188,
               612, 55, SRC_YOUTUBE));
    run_ms(20000);
    save(dir, "18-youtube-idle-paused-swayed");
    ui_set_idle(false);

    show(track("Harbour Lights", "Nora Vale", PLAY_PLAYING, 63, 241, 55, SRC_SPOTIFY));
    ui_set_hint("Keep holding: back to Clawdmeter");
    run_ms(200);
    save(dir, "19-spotify");
    ui_set_hint("");
    ui_set_idle(true);
    run_ms(1000);
    save(dir, "20-spotify-idle");
    show(track("Harbour Lights", "Nora Vale", PLAY_PAUSED, 64, 241, 55, SRC_SPOTIFY));
    run_ms(1000);
    save(dir, "21-spotify-idle-paused");
    ui_set_idle(false);

    // A source change alone, then back to a player that is not known.
    show(track("Harbour Lights", "Nora Vale", PLAY_PAUSED, 64, 241, 55, SRC_OTHER));
    run_ms(200);
    save(dir, "22-other-again");
    return 0;
}
