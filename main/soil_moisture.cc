#include "soil_moisture.h"
#include "application.h"
#include "assets/lang_config.h"
// #include "my_display.h"
#include "driver/gpio.h"

#define TAG "SOIL_MOISTURE"

SoilMoisture::SoilMoisture(){
    ESP_LOGI(TAG, "Soil Moisture Constructor");
    gpio_config_t io_conf = {
        .pin_bit_mask= 1ULL<<GPIO_NUM_2,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    gpio_config(&io_conf);
}
SoilMoisture::~SoilMoisture(){
    // ESP_ERROR_CHECK(adc_oneshot_del_unit(adc_handle));
}

void SoilMoisture::init_adc() {
    ESP_LOGI(TAG, "SoilMoisture::init_adc");
    if(inited){
        ESP_LOGI(TAG, "SoilMoisture::init_adc already inited");
        return;
    }
    // 1. 配置ADC单次采样模式
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = ADC_UNIT,
        .clk_src = ADC_RTC_CLK_SRC_DEFAULT,
        .ulp_mode = ADC_ULP_MODE_DISABLE
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc_handle));

    // 2. 配置ADC通道
    adc_oneshot_chan_cfg_t chan_config = {
        .atten = ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, ADC_CHANNEL, &chan_config));

    // 3. 初始化ADC校准
    adc_cali_curve_fitting_config_t cali_config = {
        .unit_id = ADC_UNIT,
        .atten = ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT
    };
    ESP_ERROR_CHECK(adc_cali_create_scheme_curve_fitting(&cali_config, &cali_handle));

    inited=true;
}

int SoilMoisture::have_water(){
    int res=gpio_get_level(GPIO_NUM_2);
    return (res+1)%2; //; 1 to 0 , 0 to 1
}

uint32_t SoilMoisture::read_soil_moisture() {
    if (!inited){return 0;}
    int adc_raw;
    uint32_t adc_sum = 0;
    
    for (int i = 0; i < SAMPLE_NUM; i++) {
        ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, ADC_CHANNEL, &adc_raw));
        adc_sum += adc_raw;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    
    uint32_t adc_avg = adc_sum / SAMPLE_NUM;
    int voltage = 0;
    adc_cali_raw_to_voltage(cali_handle, adc_avg, &voltage);
    // ESP_LOGI(TAG, "ADC: %d, Voltage: %dmV", adc_avg, voltage);
    
    return adc_avg;
}

uint8_t SoilMoisture::calculate_moisture_percent(uint32_t adc_value) {
    if (adc_value >= DRY_VALUE) return 0;
    if (adc_value <= WET_VALUE) return 100;
    return 100 - ((adc_value - WET_VALUE) * 100) / (DRY_VALUE - WET_VALUE);
}

bool isNightTime() {
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    
    int current_hour = tm->tm_hour;  // 获取当前小时 (0-23)
    
    // 判断是否在晚上11点(23点)到早上8点之间
    // 包括23:00到07:59，不包括08:00
    return false;
    if (current_hour >= 23 || current_hour < 8) {
    // if (current_hour >= 23 || current_hour < 8) {
        return true;  // 是夜间时段
    } else {
        return false; // 不是夜间时段
    }
}

void SoilMoisture::my_task(void* pvParameters){
    // auto* self = static_cast<SoilMoisture*>(pvParameters);
    // auto& app = Application::GetInstance();
    // SSD1306Display &mydisplay = SSD1306Display::getInstance();
    // DeviceState previous_state=kDeviceStateUnknown;
    // while (1) {
    //     auto state = app.GetDeviceState();
    //     if(isNightTime()||(state != kDeviceStateIdle && state != kDeviceStateDry && state != kDeviceStateWatering)){ 
    //         // 夜晚不检测，非空闲不检测，非干旱不检测, 非浇水中不检测
    //         ESP_LOGI(TAG, "跳过检测土壤湿度");
    //         vTaskDelay(pdMS_TO_TICKS(2000)); // 2秒间隔
    //         continue;
    //     }
    //     // 读取湿度
    //     uint32_t adc_value = self->read_soil_moisture();
    //     uint8_t moisture_percent = self->calculate_moisture_percent(adc_value);
        
    //     // 打印结果
    //     ESP_LOGI(TAG, "Moisture: %d%% (Raw ADC: %d)", moisture_percent, adc_value);
        
    //     ESP_LOGI(TAG, "state %d",state);
        
    //     // 根据湿度做出判断
    //     if (moisture_percent < 30) {
    //         ESP_LOGI(TAG, "moisture_percent < 30");
    //         // 缺水状态 todo 提示三声音,每声间隔10秒（也就是用时30s，如果期间有对话怎么处理？），同时显示表情：哭
    //         // state = kDeviceStateDry;
    //         if(state != previous_state){
    //             Application::GetInstance().SetDeviceState(kDeviceStateDry);
    //             for(int i = 0; i < 3; i++){
    //                 mydisplay.ShowText("ToT");
    //                 app.PlaySound(Lang::Sounds::P3_TIP);
    //                 vTaskDelay(pdMS_TO_TICKS(10000));
    //             }
    //             // previous_state=kDeviceStateDry;
    //         }

    //     } 
    //     else if (moisture_percent >= 30 && moisture_percent < 70){
    //         ESP_LOGI(TAG, "moisture_percent 30-70");
    //         // 浇水中 切换表情为xxx
    //         // state = kDeviceStateWatering;
    //         if(state != previous_state){
    //             app.SetDeviceState(kDeviceStateWatering);
    //             mydisplay.ShowText("-_-");
    //             // previous_state=kDeviceStateWatering;
    //         }
    //     }
    //     else if (moisture_percent >= 70) {
    //         ESP_LOGI(TAG, "moisture_percent >= 70");
    //         // 浇水完成
    //         // state = kDeviceStateIdle;
    //         if(state != previous_state){
    //             app.SetDeviceState(kDeviceStateIdle);
    //             mydisplay.ShowText("^_^");
    //             // 提示语音：喝得好饱
    //             // previous_state=kDeviceStateIdle;
    //         }
    //         // ESP_LOGW(TAG, "⚠️ Soil too wet!");
    //     } else {
    //         // ESP_LOGI(TAG, "✅ Moisture level normal");
    //     }

    //     vTaskDelay(pdMS_TO_TICKS(1000)); // 2秒间隔
    // }
}

void SoilMoisture::start(){
    xTaskCreate(my_task, "soil_moisture", 2048*2, this, 3, NULL);
}

void SoilMoisture::stop(){

}

