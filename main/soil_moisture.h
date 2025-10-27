#pragma once

#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"

#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_1
#define ADC_ATTEN ADC_ATTEN_DB_12
#define SAMPLE_NUM 64
#define DRY_VALUE 4095
#define WET_VALUE 1500

class SoilMoisture {
private:
    SoilMoisture();
    ~SoilMoisture();
    adc_oneshot_unit_handle_t adc_handle;
    adc_cali_handle_t cali_handle;

    static void my_task(void* pvParameters);
    bool inited=false;
public:
    static SoilMoisture& getInstance() {
        static SoilMoisture instance;
        return instance;
    }
    SoilMoisture(const SoilMoisture&) = delete;
    SoilMoisture& operator=(const SoilMoisture&) = delete;
    void init_adc();
    void start();
    void stop();
    uint32_t read_soil_moisture();
    uint8_t calculate_moisture_percent(uint32_t adc_value);
    int have_water();
};