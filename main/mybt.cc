// #include "mybt.h"
// static const char *TAG = "BLUETOOTH_EXAMPLE"; 
// MyBT::MyBT() {
//     ESP_LOGI(TAG, "[ 1 ] Init Bluetooth");
//     ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));
//     esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
//     ESP_ERROR_CHECK(esp_bt_controller_init(&bt_cfg));
//     ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT));
//     ESP_ERROR_CHECK(esp_bluedroid_init());
//     ESP_ERROR_CHECK(esp_bluedroid_enable());

//     esp_bt_dev_set_device_name("XIAOZHI_AUDIO");
//     esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
// }


// MyBT::~MyBT() {
//     ESP_ERROR_CHECK(esp_bluedroid_disable());
//     ESP_ERROR_CHECK(esp_bluedroid_deinit());
//     ESP_ERROR_CHECK(esp_bt_controller_disable());
//     ESP_ERROR_CHECK(esp_bt_controller_deinit());

//     // esp_bluedroid_disable();
//     // esp_bluedroid_deinit();
//     // esp_bt_controller_disable();
//     // esp_bt_controller_deinit();
//     esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
// }