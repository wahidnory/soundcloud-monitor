#include "slot.h"
#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

// The app slot that isn't running, or null when the table has only one.
static const esp_partition_t* other_slot(void) {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* next = esp_ota_get_next_update_partition(running);
    if (!running || !next || next->address == running->address) return nullptr;
    return next;
}

void slot_print(void) {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* other = other_slot();
    esp_app_desc_t desc;
    const bool other_app = other && esp_ota_get_partition_description(other, &desc) == ESP_OK;
    Serial.printf("{\"app\":\"media-remote\",\"slot\":\"%s\",\"other\":\"%s\",\"other_app\":%s}\n",
                  running ? running->label : "?", other ? other->label : "", other_app ? "true" : "false");
}

bool slot_switch(void) {
    const esp_partition_t* other = other_slot();
    if (!other) {
        Serial.println("Slot: this partition table has one app slot");
        return false;
    }
    // Verifies the whole image before it writes the boot choice.
    const esp_err_t err = esp_ota_set_boot_partition(other);
    if (err != ESP_OK) {
        Serial.printf("Slot: %s holds no valid app (%s), staying here\n", other->label, esp_err_to_name(err));
        return false;
    }
    Serial.printf("Slot: restarting into %s\n", other->label);
    Serial.flush();
    esp_restart();
    return true;
}
