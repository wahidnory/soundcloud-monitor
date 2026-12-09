#pragma once
// The Waveshare ESP32-C6-Touch-AMOLED-2.16: CO5300 480×480 AMOLED over QSPI,
// CST9217 touch, AXP2101 PMU, two GPIO buttons and the PMU's PWR key. Pins
// and init order are those of Clawdmeter's waveshare_amoled_216_c6 board.
#include <stdint.h>

#define SCREEN_W 480
#define SCREEN_H 480

// Rails up, panel reset, display, touch, buttons. False when the display
// didn't start (the app is then reachable over serial only).
bool board_begin(void);

void board_draw(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* pixels);
void board_set_brightness(uint8_t level);

// The latest touch point; false when no finger is down.
bool board_touch(uint16_t* x, uint16_t* y);

bool board_left_down(void);    // BOOT, GPIO 9
bool board_right_down(void);   // GPIO 10
bool board_pwr_clicked(void);  // true once per short press of PWR

// The battery, as the PMU's gauge reads it. `percent` is -1 when no battery
// is connected or the gauge has no reading.
struct Battery {
    int  percent;
    bool charging;
    bool usb;       // power comes in over USB
};
Battery board_battery(void);
