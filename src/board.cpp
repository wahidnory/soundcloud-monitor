#include "board.h"
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TouchDrvCST.hpp>
#include <Wire.h>
#include <XPowersLib.h>

#define LCD_CS      15
#define LCD_SCLK    0
#define LCD_SDIO0   1
#define LCD_SDIO1   2
#define LCD_SDIO2   3
#define LCD_SDIO3   4
#define IIC_SDA     8
#define IIC_SCL     7
#define TP_INT      5
#define TP_RST      11
#define TP_ADDR     0x5A
#define BTN_LEFT    9
#define BTN_RIGHT   10

#define BATTERY_POLL_MS 2000

static XPowersPMU       pmu;
static bool             pmu_ok = false;
static Arduino_DataBus* bus = nullptr;
static Arduino_CO5300*  panel = nullptr;
static TouchDrvCST92xx  touch;
static bool             touch_ok = false;
static volatile bool    touch_irq = false;
static bool             touch_down = false;
static uint16_t         touch_x = 0, touch_y = 0;

static void IRAM_ATTR on_touch_irq(void) { touch_irq = true; }

// The panel and touch run from the AXP2101's ALDO rails, and ALDO3 is the
// panel's reset line: all four to 3.3 V, then pulse ALDO3.
static void rails_up(void) {
    Wire.begin(IIC_SDA, IIC_SCL);
    pmu_ok = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
    if (!pmu_ok) {
        Serial.println("AXP2101 init failed");
        return;
    }
    pmu.setALDO1Voltage(3300);
    pmu.setALDO2Voltage(3300);
    pmu.setALDO3Voltage(3300);
    pmu.setALDO4Voltage(3300);
    pmu.enableALDO1();
    pmu.enableALDO2();
    pmu.enableALDO4();
    pmu.enableALDO3();
    delay(100);
    pmu.disableALDO3();
    delay(100);
    pmu.enableALDO3();
    delay(100);

    // The gauge estimates the percentage from the battery voltage. It can
    // latch into a wrong reading that outlives a restart (the battery keeps
    // it powered), so it starts over from the present voltage.
    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
    pmu.enableGauge();
    pmu.resetGauge();

    // PWR short presses arrive as a PMU interrupt flag, polled in
    // board_pwr_clicked().
    pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu.clearIrqStatus();
    pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
}

bool board_begin(void) {
    pinMode(BTN_LEFT, INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);
    rails_up();

    bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
    panel = new Arduino_CO5300(bus, GFX_NOT_DEFINED, 0, SCREEN_W, SCREEN_H, 0, 0, 0, 0);
    if (!panel->begin()) return false;
    // What the driver's init leaves out on this panel: the driving voltages
    // on manufacturer page 0x20, and the orientation that is upright on the
    // desk stand.
    bus->beginWrite();
    bus->writeC8D8(0xFE, 0x20);
    bus->writeC8D8(0x19, 0x10);
    bus->writeC8D8(0x1C, 0xA0);
    bus->writeC8D8(0xFE, 0x00);
    bus->writeC8D8(0x36, 0x30);
    bus->endWrite();
    delay(20);
    panel->fillScreen(0x0000);

    // Touch axes are swapped and X is mirrored against that orientation.
    touch.setPins(TP_RST, TP_INT);
    touch_ok = touch.begin(Wire, TP_ADDR);
    if (touch_ok) {
        touch.setMaxCoordinates(SCREEN_W, SCREEN_H);
        touch.setSwapXY(true);
        touch.setMirrorXY(true, false);
        pinMode(TP_INT, INPUT_PULLUP);
        attachInterrupt(TP_INT, on_touch_irq, FALLING);
    } else {
        Serial.println("Touch init failed");
    }
    return true;
}

void board_draw(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* pixels) {
    if (panel) panel->draw16bitRGBBitmap(x, y, (uint16_t*)pixels, w, h);
}

void board_set_brightness(uint8_t level) {
    if (panel) panel->setBrightness(level);
}

bool board_touch(uint16_t* x, uint16_t* y) {
    if (touch_ok && touch_irq) {
        touch_irq = false;
        const TouchPoints& pts = touch.getTouchPoints();
        touch_down = pts.hasPoints();
        if (touch_down) {
            touch_x = pts.getPoint(0).x;
            touch_y = pts.getPoint(0).y;
        }
    }
    *x = touch_x;
    *y = touch_y;
    return touch_down;
}

bool board_left_down(void)  { return digitalRead(BTN_LEFT) == LOW; }
bool board_right_down(void) { return digitalRead(BTN_RIGHT) == LOW; }

Battery board_battery(void) {
    static Battery  cached = { -1, false, false };
    static uint32_t polled_at = 0;
    static bool     polled = false;
    if (!pmu_ok) return cached;
    if (polled && millis() - polled_at < BATTERY_POLL_MS) return cached;
    polled = true;
    polled_at = millis();
    const int percent = pmu.isBatteryConnect() ? pmu.getBatteryPercent() : -1;
    cached.percent = percent > 100 ? 100 : percent;
    cached.charging = pmu.isCharging();
    cached.usb = pmu.isVbusIn();
    return cached;
}

bool board_pwr_clicked(void) {
    static uint32_t polled_at = 0;
    if (!pmu_ok || millis() - polled_at < 50) return false;
    polled_at = millis();
    pmu.getIrqStatus();
    const bool clicked = pmu.isPekeyShortPressIrq();
    pmu.clearIrqStatus();
    return clicked;
}
