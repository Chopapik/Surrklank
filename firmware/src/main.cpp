#include "ble_connection.h"
#include "atx_power.h"
#include "ota_update.h"
#include "instruments.h"
#include "motion_bus.h"
#include "panel.h"
#include "nvs_flash.h"
#include "esp_event.h"
extern "C" void app_main(){
    ESP_ERROR_CHECK(atx::init());
    esp_err_t error=nvs_flash_init();
    if(error==ESP_ERR_NVS_NO_FREE_PAGES||error==ESP_ERR_NVS_NEW_VERSION_FOUND){ESP_ERROR_CHECK(nvs_flash_erase());error=nvs_flash_init();}
    ESP_ERROR_CHECK(error);
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    // Instruments first: the motion task calls their hooks from its first pass.
    ESP_ERROR_CHECK(instruments::init());
    ESP_ERROR_CHECK(motion::init());
    ESP_ERROR_CHECK(panel::init());
    ESP_ERROR_CHECK(ble::init());
    ESP_ERROR_CHECK(ota::init());
    ESP_ERROR_CHECK(ble::start());
}
