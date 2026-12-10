#include "link.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>

#define RX_MAX 320

static NimBLECharacteristic* tx_char = nullptr;
static volatile bool connected = false;

// A write lands on the NimBLE task; the loop picks it up from here.
static SemaphoreHandle_t rx_lock = nullptr;
static char rx_buf[RX_MAX];
static bool rx_pending = false;

class ServerEvents : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* server, NimBLEConnInfo& info) override {
        connected = true;
        Serial.printf("Link: connected from %s (interval %u, timeout %u)\n", info.getAddress().toString().c_str(),
                      info.getConnInterval(), info.getConnTimeout());
        // Ask for a 6 s supervision timeout (see the PPCP flags in
        // platformio.ini): interval 15-30 ms, no latency.
        server->updateConnParams(info.getConnHandle(), 12, 24, 0, 600);
    }
    void onConnParamsUpdate(NimBLEConnInfo& info) override {
        Serial.printf("Link: interval %u, timeout %u\n", info.getConnInterval(), info.getConnTimeout());
    }
    void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
        connected = false;
        Serial.printf("Link: disconnected (reason %d), advertising\n", reason);
        NimBLEDevice::startAdvertising();
    }
};

class RxEvents : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* chr, NimBLEConnInfo&) override {
        const NimBLEAttValue value = chr->getValue();
        const size_t n = value.size() < RX_MAX - 1 ? value.size() : RX_MAX - 1;
        xSemaphoreTake(rx_lock, portMAX_DELAY);
        memcpy(rx_buf, value.data(), n);
        rx_buf[n] = '\0';
        rx_pending = true;
        xSemaphoreGive(rx_lock);
    }
};

// Clawdmeter in the other slot runs on the same chip and is bonded to the
// computer under the chip's public address, with other services. This app
// uses a static random address made from that one, so the computer sees a
// second device and keeps nothing it cached for Clawdmeter.
static void use_own_address(void) {
    uint8_t addr[6];
    memcpy(addr, NimBLEDevice::getAddress().getBase()->val, sizeof(addr));   // little-endian
    addr[0] ^= 0x5A;
    addr[1] ^= 0xA5;
    addr[5] |= 0xC0;   // the two top bits mark a static random address
    if (NimBLEDevice::setOwnAddr(addr)) NimBLEDevice::setOwnAddrType(BLE_OWN_ADDR_RANDOM);
}

void link_begin(void) {
    rx_lock = xSemaphoreCreateMutex();

    NimBLEDevice::init(LINK_NAME);
    use_own_address();

    NimBLEServer* server = NimBLEDevice::createServer();
    static ServerEvents server_events;
    server->setCallbacks(&server_events);

    NimBLEService* svc = server->createService(LINK_SERVICE_UUID);
    NimBLECharacteristic* rx_char =
        svc->createCharacteristic(LINK_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR, RX_MAX);
    static RxEvents rx_events;
    rx_char->setCallbacks(&rx_events);
    tx_char = svc->createCharacteristic(LINK_TX_UUID, NIMBLE_PROPERTY::NOTIFY);
    svc->start();
    server->start();

    // The service UUID goes in the advertisement (the helper scans for it),
    // the name in the scan response.
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(LINK_SERVICE_UUID);
    NimBLEAdvertisementData scan_response;
    scan_response.setName(LINK_NAME);
    adv->setScanResponseData(scan_response);
    adv->enableScanResponse(true);
    adv->start();
    Serial.printf("Link: advertising as \"%s\" (%s)\n", LINK_NAME, NimBLEDevice::getAddress().toString().c_str());
}

bool link_connected(void) { return connected; }

bool link_take(NowPlaying* out) {
    char json[RX_MAX];
    xSemaphoreTake(rx_lock, portMAX_DELAY);
    const bool pending = rx_pending;
    if (pending) {
        memcpy(json, rx_buf, sizeof(json));
        rx_pending = false;
    }
    xSemaphoreGive(rx_lock);
    if (!pending) return false;

    JsonDocument doc;
    if (deserializeJson(doc, json)) {
        Serial.println("Link: write was not JSON, dropped");
        return false;
    }
    strlcpy(out->title, doc["t"] | "", sizeof(out->title));
    strlcpy(out->artist, doc["a"] | "", sizeof(out->artist));
    const int s = doc["s"] | 0;
    out->state = s == 1 ? PLAY_PLAYING : s == 2 ? PLAY_PAUSED : PLAY_NONE;
    out->position_s = doc["p"] | 0;
    out->duration_s = doc["d"] | 0;
    out->volume = doc["v"] | -1;
    const char* src = doc["src"] | "";
    out->source = strcmp(src, "sc") == 0   ? SRC_SOUNDCLOUD
                  : strcmp(src, "yt") == 0 ? SRC_YOUTUBE
                  : strcmp(src, "sp") == 0 ? SRC_SPOTIFY
                                           : SRC_OTHER;
    return true;
}

void link_send(char command) {
    if (!connected || !tx_char) return;
    tx_char->notify((const uint8_t*)&command, 1);
    Serial.printf("Link: sent '%c'\n", command);
}
