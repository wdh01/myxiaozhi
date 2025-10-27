#include <esp_log.h>
#include <esp_err.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <driver/gpio.h>
#include <esp_event.h>

#include "application.h"
#include "system_info.h"
#include "soil_moisture.h"
// #include "mybt.h"
#include "esp_psram.h"
#include "esp_task_wdt.h"
#include "fs.h"

#define TAG "main"


// void check_psram() {
//     if (esp_psram_init()) {
//         printf("PSRAM initialized successfully.\n");
//     } else {
//         printf("PSRAM initialization failed.\n");
//     }
// }
extern "C" void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(1000));

    // Initialize the default event loop
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Initialize NVS flash for WiFi configuration
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS flash to fix corruption");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    
    // mydisplay.start();
    // ESP_LOGI(TAG, "启动屏幕...");
    // mydisplay.waitForInitialization();
    // ESP_LOGI(TAG, "启动屏幕...完毕");
    // init_filesystem();

    ESP_LOGI(TAG, "程序启动中...");
    auto& soil = SoilMoisture::getInstance();
    auto& app = Application::GetInstance();
    // MyBT bt=MyBT();
    app.Start();
    // app.MainEventLoop();
}
