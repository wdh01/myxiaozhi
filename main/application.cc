#include "application.h"
#include "board.h"
#include "system_info.h"
#include "audio_codec.h"
#include "mqtt_protocol.h"
#include "websocket_protocol.h"
#include "esp_task_wdt.h"
// #include "font_awesome_symbols.h"
#include "assets/lang_config.h"
#include "mcp_server.h"

#include <cstring>
#include <string>
#include <esp_log.h>
#include <cJSON.h>
#include <driver/gpio.h>
#include <arpa/inet.h>
#include "fs.h"

#define TAG "Application"
#define DEBUGTAG "DEBUG"

static const char *const STATE_STRINGS[] = {
    "unknown",
    "starting",
    "configuring",
    "idle",
    "connecting",
    "listening",
    "speaking",
    "upgrading",
    "activating",
    "audio_testing",
    "fatal_error",
    "invalid_state"};

Application::Application()
{
    event_group_ = xEventGroupCreate();

#if CONFIG_USE_DEVICE_AEC && CONFIG_USE_SERVER_AEC
#error "CONFIG_USE_DEVICE_AEC and CONFIG_USE_SERVER_AEC cannot be enabled at the same time"
#elif CONFIG_USE_DEVICE_AEC
    aec_mode_ = kAecOnDeviceSide;
#elif CONFIG_USE_SERVER_AEC
    aec_mode_ = kAecOnServerSide;
#else
    aec_mode_ = kAecOff;
#endif

    esp_timer_create_args_t clock_timer_args = {
        .callback = [](void *arg)
        {
            Application *app = (Application *)arg;
            // app->OnClockTimer();
            // 只设置标志位，不直接执行耗时操作
            xEventGroupSetBits(app->event_group_, MAIN_EVENT_CLOCK_UPDATE);
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "clock_timer",
        .skip_unhandled_events = true};
    esp_timer_create(&clock_timer_args, &clock_timer_handle_);
}

Application::~Application()
{
    if (clock_timer_handle_ != nullptr)
    {
        esp_timer_stop(clock_timer_handle_);
        esp_timer_delete(clock_timer_handle_);
    }
    vEventGroupDelete(event_group_);
}

void Application::CheckNewVersion(Ota& ota) {
    const int MAX_RETRY = 10;
    int retry_count = 0;
    int retry_delay = 10; // 初始重试延迟为10秒

    auto& board = Board::GetInstance();
    while (true) {
        SetDeviceState(kDeviceStateActivating);

        if (!ota.CheckVersion()) {
            retry_count++;
            if (retry_count >= MAX_RETRY) {
                ESP_LOGE(TAG, "Too many retries, exit version check");
                return;
            }

            char buffer[128];
            snprintf(buffer, sizeof(buffer), Lang::Strings::CHECK_NEW_VERSION_FAILED, retry_delay, ota.GetCheckVersionUrl().c_str());
            Alert(Lang::Strings::ERROR, buffer, "sad", Lang::Sounds::P3_EXCLAMATION);

            ESP_LOGW(TAG, "Check new version failed, retry in %d seconds (%d/%d)", retry_delay, retry_count, MAX_RETRY);
            for (int i = 0; i < retry_delay; i++) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                if (device_state_ == kDeviceStateIdle) {
                    break;
                }
            }
            retry_delay *= 2; // 每次重试后延迟时间翻倍
            continue;
        }
        retry_count = 0;
        retry_delay = 10; // 重置重试延迟时间

        // No new version, mark the current version as valid
        ota.MarkCurrentVersionValid();
        if (!ota.HasActivationCode() && !ota.HasActivationChallenge()) {
            xEventGroupSetBits(event_group_, MAIN_EVENT_CHECK_NEW_VERSION_DONE);
            // Exit the loop if done checking new version
            break;
        }

        //mydisplay.ShowText("activate");
        // Activation code is shown to the user and waiting for the user to input
        if (ota.HasActivationCode()) {
            ShowActivationCode(ota.GetActivationCode(), ota.GetActivationMessage());
        }

        // This will block the loop until the activation is done or timeout
        for (int i = 0; i < 10; ++i) {
            ESP_LOGI(TAG, "Activating... %d/%d", i + 1, 10);
            esp_err_t err = ota.Activate();
            if (err == ESP_OK) {
                xEventGroupSetBits(event_group_, MAIN_EVENT_CHECK_NEW_VERSION_DONE);
                break;
            } else if (err == ESP_ERR_TIMEOUT) {
                vTaskDelay(pdMS_TO_TICKS(3000));
            } else {
                vTaskDelay(pdMS_TO_TICKS(10000));
            }
            if (device_state_ == kDeviceStateIdle) {
                break;
            }
        }
    }
}

void Application::ShowActivationCode(const std::string& code, const std::string& message) {
    struct digit_sound {
        char digit;
        const std::string_view& sound;
    };
    static const std::array<digit_sound, 10> digit_sounds{{
        digit_sound{'0', Lang::Sounds::P3_0},
        digit_sound{'1', Lang::Sounds::P3_1}, 
        digit_sound{'2', Lang::Sounds::P3_2},
        digit_sound{'3', Lang::Sounds::P3_3},
        digit_sound{'4', Lang::Sounds::P3_4},
        digit_sound{'5', Lang::Sounds::P3_5},
        digit_sound{'6', Lang::Sounds::P3_6},
        digit_sound{'7', Lang::Sounds::P3_7},
        digit_sound{'8', Lang::Sounds::P3_8},
        digit_sound{'9', Lang::Sounds::P3_9}
    }};

    // This sentence uses 9KB of SRAM, so we need to wait for it to finish
    Alert(Lang::Strings::ACTIVATION, message.c_str(), "happy", Lang::Sounds::P3_ACTIVATION);

    for (const auto& digit : code) {
        auto it = std::find_if(digit_sounds.begin(), digit_sounds.end(),
            [digit](const digit_sound& ds) { return ds.digit == digit; });
        if (it != digit_sounds.end()) {
            audio_service_.PlaySound(it->sound);
        }
    }
}


void Application::Alert(const char *status, const char *message, const char *emotion, const std::string_view &sound)
{
    ESP_LOGW(TAG, "Alert %s: %s [%s]", status, message, emotion);
    if (!sound.empty())
    {
        audio_service_.PlaySound(sound);
    }
}

void Application::DismissAlert()
{
    if (device_state_ == kDeviceStateIdle)
    {
    }
}

void Application::ToggleChatState()
{
    if (device_state_ == kDeviceStateActivating)
    {
        SetDeviceState(kDeviceStateIdle);
        return;
    }
    else if (device_state_ == kDeviceStateWifiConfiguring)
    {
        audio_service_.EnableAudioTesting(true);
        SetDeviceState(kDeviceStateAudioTesting);
        return;
    }
    else if (device_state_ == kDeviceStateAudioTesting)
    {
        audio_service_.EnableAudioTesting(false);
        SetDeviceState(kDeviceStateWifiConfiguring);
        return;
    }

    if (!protocol_)
    {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    if (device_state_ == kDeviceStateIdle)
    {
        Schedule([this]()
                 {
            if (!protocol_->IsAudioChannelOpened()) {
                SetDeviceState(kDeviceStateConnecting);
                if (!protocol_->OpenAudioChannel()) {
                    return;
                }
            }

            SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime); });
    }
    else if (device_state_ == kDeviceStateSpeaking)
    {
        Schedule([this]()
                 { AbortSpeaking(kAbortReasonNone); });
    }
    else if (device_state_ == kDeviceStateListening)
    {
        Schedule([this]()
                 { protocol_->CloseAudioChannel(); });
    }
}

void Application::StartListening()
{
    if (device_state_ == kDeviceStateActivating)
    {
        SetDeviceState(kDeviceStateIdle);
        return;
    }
    else if (device_state_ == kDeviceStateWifiConfiguring)
    {
        audio_service_.EnableAudioTesting(true);
        SetDeviceState(kDeviceStateAudioTesting);
        return;
    }

    if (!protocol_)
    {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    if (device_state_ == kDeviceStateIdle)
    {
        Schedule([this]()
                 {
            if (!protocol_->IsAudioChannelOpened()) {
                SetDeviceState(kDeviceStateConnecting);
                if (!protocol_->OpenAudioChannel()) {
                    return;
                }
            }

            SetListeningMode(kListeningModeManualStop); });
    }
    else if (device_state_ == kDeviceStateSpeaking)
    {
        Schedule([this]()
                 {
            AbortSpeaking(kAbortReasonNone);
            SetListeningMode(kListeningModeManualStop); });
    }
}

void Application::StopListening()
{
    if (device_state_ == kDeviceStateAudioTesting)
    {
        audio_service_.EnableAudioTesting(false);
        SetDeviceState(kDeviceStateWifiConfiguring);
        return;
    }

    const std::array<int, 3> valid_states = {
        kDeviceStateListening,
        kDeviceStateSpeaking,
        kDeviceStateIdle,
    };
    // If not valid, do nothing
    if (std::find(valid_states.begin(), valid_states.end(), device_state_) == valid_states.end())
    {
        return;
    }

    Schedule([this]()
             {
        if (device_state_ == kDeviceStateListening) {
            protocol_->SendStopListening();
            SetDeviceState(kDeviceStateIdle);
        } });
}

void Application::Start()
{
    auto &board = Board::GetInstance();
    display = static_cast<LcdDisplay*>(board.GetDisplay());

    
    init_filesystem();

    // const char * path = "A:/G.jpg";
    // ESP_LOGI(TAG,"%s",path);
    // display->ShowImage(path);
    display->ShowAnimate("A:/gif-4.gif");
    SetDeviceState(kDeviceStateStarting);

    /* Setup the audio service */
    auto codec = board.GetAudioCodec();
    audio_service_.Initialize(codec);
    audio_service_.Start();

    audio_service_.PlaySound(Lang::Sounds::P3_POPUP);

    AudioServiceCallbacks callbacks;
    callbacks.on_send_queue_available = [this]()
    {
        xEventGroupSetBits(event_group_, MAIN_EVENT_SEND_AUDIO);
    };
    callbacks.on_wake_word_detected = [this](const std::string &wake_word)
    {
        xEventGroupSetBits(event_group_, MAIN_EVENT_WAKE_WORD_DETECTED);
    };
    callbacks.on_vad_change = [this](bool speaking)
    {
        xEventGroupSetBits(event_group_, MAIN_EVENT_VAD_CHANGE);
    };
    audio_service_.SetCallbacks(callbacks);

    /* Wait for the network to be ready */
    board.StartNetwork();

    // Check for new firmware version or get the MQTT broker address
    //mydisplay.ShowAnimate(UPGRADE_GIF);
    Ota ota;
    CheckNewVersion(ota);

    // Add MCP common tools before initializing the protocol
    McpServer::GetInstance().AddCommonTools();

    if (ota.HasMqttConfig())
    {
        ESP_LOGI(DEBUGTAG, "HasMqttConfig");
        protocol_ = std::make_unique<MqttProtocol>();
    }
    else if (ota.HasWebsocketConfig())
    {
        ESP_LOGI(DEBUGTAG, "HasWebsocketConfig");
        protocol_ = std::make_unique<WebsocketProtocol>();
    }
    else
    {
        ESP_LOGW(TAG, "No protocol specified in the OTA config, using MQTT");
        protocol_ = std::make_unique<MqttProtocol>();
    }
    protocol_->OnNetworkError([this](const std::string &message)
                              {
        last_error_message_ = message;
        xEventGroupSetBits(event_group_, MAIN_EVENT_ERROR); });
    protocol_->OnIncomingAudio([this](std::unique_ptr<AudioStreamPacket> packet)
                               {
        if (device_state_ == kDeviceStateSpeaking) {
            audio_service_.PushPacketToDecodeQueue(std::move(packet));
        } });
    protocol_->OnAudioChannelOpened([this, codec, &board]()
                                    {
        board.SetPowerSaveMode(false);
        if (protocol_->server_sample_rate() != codec->output_sample_rate()) {
            ESP_LOGW(TAG, "Server sample rate %d does not match device output sample rate %d, resampling may cause distortion",
                protocol_->server_sample_rate(), codec->output_sample_rate());
        } });
    protocol_->OnAudioChannelClosed([this, &board]()
                                    { board.SetPowerSaveMode(true); 
                                    SetDeviceState(kDeviceStateIdle); });
    protocol_->OnIncomingJson([this](const cJSON *root)
                              {
        // Parse JSON data
        auto type = cJSON_GetObjectItem(root, "type");
        if (strcmp(type->valuestring, "tts") == 0) {
            auto state = cJSON_GetObjectItem(root, "state");
            if (strcmp(state->valuestring, "start") == 0) {
                Schedule([this]() {
                    aborted_ = false;
                    if (device_state_ == kDeviceStateIdle || device_state_ == kDeviceStateListening) {
                        SetDeviceState(kDeviceStateSpeaking);
                    }
                });
            } else if (strcmp(state->valuestring, "stop") == 0) {
                Schedule([this]() {
                    if (device_state_ == kDeviceStateSpeaking) {
                        if (listening_mode_ == kListeningModeManualStop) {
                            SetDeviceState(kDeviceStateIdle);
                        } else {
                            SetDeviceState(kDeviceStateListening);
                        }
                    }
                });
            } else if (strcmp(state->valuestring, "sentence_start") == 0) {
                auto text = cJSON_GetObjectItem(root, "text");
                if (cJSON_IsString(text)) {
                    ESP_LOGI(TAG, "<< %s", text->valuestring);
                }
            }
        } else if (strcmp(type->valuestring, "stt") == 0) {
            auto text = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(text)) {
                ESP_LOGI(TAG, ">> %s", text->valuestring);
            }
        } else if (strcmp(type->valuestring, "llm") == 0) {
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(emotion)) {
            }
        } else if (strcmp(type->valuestring, "mcp") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            if (cJSON_IsObject(payload)) {
                McpServer::GetInstance().ParseMessage(payload);
            }
        } else if (strcmp(type->valuestring, "system") == 0) {
            auto command = cJSON_GetObjectItem(root, "command");
            if (cJSON_IsString(command)) {
                ESP_LOGI(TAG, "System command: %s", command->valuestring);
                if (strcmp(command->valuestring, "reboot") == 0) {
                    // Do a reboot if user requests a OTA update
                    Schedule([this]() {
                        Reboot();
                    });
                } else {
                    ESP_LOGW(TAG, "Unknown system command: %s", command->valuestring);
                }
            }
        } else if (strcmp(type->valuestring, "alert") == 0) {
            auto status = cJSON_GetObjectItem(root, "status");
            auto message = cJSON_GetObjectItem(root, "message");
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(status) && cJSON_IsString(message) && cJSON_IsString(emotion)) {
                Alert(status->valuestring, message->valuestring, emotion->valuestring, Lang::Sounds::P3_VIBRATION);
            } else {
                ESP_LOGW(TAG, "Alert command requires status, message and emotion");
            }
#if CONFIG_RECEIVE_CUSTOM_MESSAGE
        } else if (strcmp(type->valuestring, "custom") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            ESP_LOGI(TAG, "Received custom message: %s", cJSON_PrintUnformatted(root));
            if (cJSON_IsObject(payload)) {
            } else {
                ESP_LOGW(TAG, "Invalid custom message format: missing payload");
            }
#endif
        } else {
            ESP_LOGW(TAG, "Unknown message type: %s", type->valuestring);
        } });
    bool protocol_started = protocol_->Start();
    ESP_LOGI(TAG, "protocol_started?: %s", protocol_started ? "true" : "false");

    SetDeviceState(kDeviceStateIdle);

    has_server_time_ = ota.HasServerTime();
    if (protocol_started)
    {
        std::string message = std::string(Lang::Strings::VERSION) + ota.GetCurrentVersion();
        // Play the success sound to indicate the device is ready
        audio_service_.PlaySound(Lang::Sounds::P3_SUCCESS);
    }

    /* Start the clock timer to update the status bar */
    previous_state = kDeviceStateIdle; // 用于设置启动时有水不提示
    esp_timer_start_periodic(clock_timer_handle_, 1000 * 1000);
}

const char *GetDeviceStateString(DeviceState state)
{
    switch (state)
    {
    case kDeviceStateUnknown:
        return "未知状态";
    case kDeviceStateStarting:
        return "启动中";
    case kDeviceStateWifiConfiguring:
        return "WiFi配置中";
    case kDeviceStateIdle:
        return "空闲状态";
    case kDeviceStateConnecting:
        return "连接中";
    case kDeviceStateListening:
        return "监听中"; // 等待用户说话
    case kDeviceStateSpeaking:
        return "播报中"; // 小智说话
    case kDeviceStateUpgrading:
        return "升级中";
    case kDeviceStateActivating:
        return "激活中";
    case kDeviceStateAudioTesting:
        return "音频测试中";
    case kDeviceStateFatalError:
        return "致命错误";
    case kDeviceStateDry:
        return "缺水";
    case kDeviceStateWatering:
        return "浇水中";
    default:
        return "未知状态";
    }
}

// Add a async task to MainLoop
void Application::Schedule(std::function<void()> callback)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        main_tasks_.push_back(std::move(callback));
    }
    xEventGroupSetBits(event_group_, MAIN_EVENT_SCHEDULE);
}

// The Main Event Loop controls the chat state and websocket connection
// If other tasks need to access the websocket or chat state,
// they should use Schedule to call this function
void Application::MainEventLoop()
{
    // Raise the priority of the main event loop to avoid being interrupted by background tasks (which has priority 2)
    vTaskPrioritySet(NULL, 3);

    while (true)
    {
        auto bits = xEventGroupWaitBits(event_group_, MAIN_EVENT_SCHEDULE | MAIN_EVENT_SEND_AUDIO | MAIN_EVENT_WAKE_WORD_DETECTED | MAIN_EVENT_VAD_CHANGE | MAIN_EVENT_ERROR | MAIN_EVENT_CLOCK_UPDATE, pdTRUE, pdFALSE, portMAX_DELAY);
        // 处理时钟更新事件

        if (bits & MAIN_EVENT_WAKE_WORD_DETECTED)
        {
            OnWakeWordDetected();
        }
        if (bits & MAIN_EVENT_ERROR)
        {
            SetDeviceState(kDeviceStateIdle);
            Alert(Lang::Strings::ERROR, last_error_message_.c_str(), "sad", Lang::Sounds::P3_EXCLAMATION);
        }

        if (bits & MAIN_EVENT_SEND_AUDIO)
        {
            while (auto packet = audio_service_.PopPacketFromSendQueue())
            {
                if (!protocol_->SendAudio(std::move(packet)))
                {
                    break;
                }
            }
        }

        if (bits & MAIN_EVENT_CLOCK_UPDATE)
        {
            HandleClockUpdate();
        }
        if (bits & MAIN_EVENT_VAD_CHANGE)
        {
            if (device_state_ == kDeviceStateListening)
            {
                auto led = Board::GetInstance().GetLed();
                led->OnStateChanged();
            }
        }

        if (bits & MAIN_EVENT_SCHEDULE)
        {
            std::unique_lock<std::mutex> lock(mutex_);
            auto tasks = std::move(main_tasks_);
            lock.unlock();
            for (auto &task : tasks)
            {
                task();
            }
        }
    }
}

void Application::OnWakeWordDetected()
{
    if (!protocol_)
    {
        return;
    }

    if (device_state_ == kDeviceStateIdle || device_state_ == kDeviceStateDry || device_state_ == kDeviceStateWatering)
    {
        audio_service_.EncodeWakeWord();

        if (!protocol_->IsAudioChannelOpened())
        {
            SetDeviceState(kDeviceStateConnecting);
            if (!protocol_->OpenAudioChannel())
            {
                audio_service_.EnableWakeWordDetection(true);
                return;
            }
        }

        auto wake_word = audio_service_.GetLastWakeWord();
        ESP_LOGI(TAG, "Wake word detected: %s", wake_word.c_str());
#if CONFIG_USE_AFE_WAKE_WORD || CONFIG_USE_CUSTOM_WAKE_WORD
        // Encode and send the wake word data to the server
        while (auto packet = audio_service_.PopWakeWordPacket())
        {
            protocol_->SendAudio(std::move(packet));
        }
        // Set the chat state to wake word detected
        protocol_->SendWakeWordDetected(wake_word);
        SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
#else
        SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
        // Play the pop up sound to indicate the wake word is detected
        audio_service_.PlaySound(Lang::Sounds::P3_POPUP);
#endif
    }
    else if (device_state_ == kDeviceStateSpeaking)
    {
        AbortSpeaking(kAbortReasonWakeWordDetected);
    }
    else if (device_state_ == kDeviceStateActivating)
    {
        SetDeviceState(kDeviceStateIdle);
    }
}

void Application::AbortSpeaking(AbortReason reason)
{
    ESP_LOGI(TAG, "Abort speaking");
    aborted_ = true;
    protocol_->SendAbortSpeaking(reason);
}

void Application::SetListeningMode(ListeningMode mode)
{
    listening_mode_ = mode;
    SetDeviceState(kDeviceStateListening);
}

void Application::SetDeviceState(DeviceState state)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    if (device_state_ == state)
    {
        return;
    }

    clock_ticks_ = 0;
    previous_state = device_state_;
    device_state_ = state;
    // ESP_LOGI(TAG, "STATE: %s", STATE_STRINGS[device_state_]);

    // Send the state change event
    DeviceStateEventManager::GetInstance().PostStateChangeEvent(previous_state, state);

    auto &board = Board::GetInstance();
    auto led = board.GetLed();
    led->OnStateChanged();
    switch (state)
    {
    case kDeviceStateUnknown:
    case kDeviceStateIdle:
        audio_service_.EnableVoiceProcessing(false);
        audio_service_.EnableWakeWordDetection(true);
        break;
    case kDeviceStateDry:
        audio_service_.EnableVoiceProcessing(false);
    case kDeviceStateConnecting:
        break;
    case kDeviceStateListening:
        // Make sure the audio processor is running
        if (!audio_service_.IsAudioProcessorRunning())
        {
            ESP_LOGI(TAG, "EnableVoiceProcessing(true), EnableWakeWordDetection(false)");
            // Send the start listening command
            protocol_->SendStartListening(listening_mode_);
            audio_service_.EnableVoiceProcessing(true);
            audio_service_.EnableWakeWordDetection(false);
        }
        break;
    case kDeviceStateSpeaking:
        if (listening_mode_ != kListeningModeRealtime)
        {
            audio_service_.EnableVoiceProcessing(false);
            // Only AFE wake word can be detected in speaking mode
#if CONFIG_USE_AFE_WAKE_WORD
            audio_service_.EnableWakeWordDetection(true);
#else
            audio_service_.EnableWakeWordDetection(false);
#endif
        }
        audio_service_.ResetDecoder();
        break;
    default:
        // Do nothing
        break;
    }
}

void Application::Reboot()
{
    ESP_LOGI(TAG, "Rebooting...");
    esp_restart();
}

void Application::WakeWordInvoke(const std::string &wake_word)
{
    if (device_state_ == kDeviceStateIdle)
    {
        ToggleChatState();
        Schedule([this, wake_word]()
                 {
            if (protocol_) {
                protocol_->SendWakeWordDetected(wake_word); 
            } });
    }
    else if (device_state_ == kDeviceStateSpeaking)
    {
        Schedule([this]()
                 { AbortSpeaking(kAbortReasonNone); });
    }
    else if (device_state_ == kDeviceStateListening)
    {
        ESP_LOGI(TAG, "WakeWordInvoke. CloseAudioChannel");

        Schedule([this]()
                 {
            if (protocol_) {
                protocol_->CloseAudioChannel();
            } });
    }
}

bool Application::CanEnterSleepMode()
{
    if (device_state_ != kDeviceStateIdle)
    {
        return false;
    }

    if (protocol_ && protocol_->IsAudioChannelOpened())
    {
        return false;
    }

    if (!audio_service_.IsIdle())
    {
        return false;
    }

    // Now it is safe to enter sleep mode
    return true;
}

void Application::SendMcpMessage(const std::string &payload)
{
    Schedule([this, payload]()
             {
        if (protocol_) {
            protocol_->SendMcpMessage(payload);
        } });
}

void Application::SetAecMode(AecMode mode)
{
    aec_mode_ = mode;
    Schedule([this]()
             {
        // auto& board = Board::GetInstance();
        switch (aec_mode_) {
        case kAecOff:
            audio_service_.EnableDeviceAec(false);
            break;
        case kAecOnServerSide:
            audio_service_.EnableDeviceAec(false);
            break;
        case kAecOnDeviceSide:
            audio_service_.EnableDeviceAec(true);
            break;
        }

        // If the AEC mode is changed, close the audio channel
        if (protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        } });
}

void Application::PlaySound(const std::string_view &sound)
{
    audio_service_.PlaySound(sound);
}

bool Application::isNightTime()
{
    return false;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);

    int current_hour = tm->tm_hour; // 获取当前小时 (0-23)
    if (current_hour >= 0 && current_hour < 8)
    {
        return true; // 是夜间时段
    }
    else
    {
        return false; // 不是夜间时段
    }
}
void Application::HandleClockUpdate()
{
    clock_ticks_++;
    std::string text = std::to_string(clock_ticks_);
    display->ShowText(text.c_str());

    // 定期打印内存信息
    // ESP_LOGI(TAG, "Free heap: %d", esp_get_free_heap_size());

    // 所有与时间相关的更新逻辑移到这里
    static std::chrono::system_clock::time_point last_status_update_time_;
    static int smile_times = 0;
    static int cry_times = 0;
    static int sad_times = 0;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);

    if (tm->tm_year < 2025 - 1900) // 检测时间是否正确
    {
        ESP_LOGW(TAG, "System time is not set, tm_year: %d", tm->tm_year);
        return;
    }
    DeviceState current_state = Application::GetInstance().GetDeviceState();
    const char *state_text = GetDeviceStateString(current_state);
    const char *previous_state_text = GetDeviceStateString(previous_state);
    ESP_LOGI(TAG, "当前设备状态: %s", state_text);
    ESP_LOGI(TAG, "上一个设备状态: %s", previous_state_text);

    int have_water = soil.have_water();

    ESP_LOGI(TAG, "have_water?: %d", have_water);
    ESP_LOGI(TAG, "smile_times: %d", smile_times);
    ESP_LOGI(TAG, "cry_times: %d", cry_times);
    ESP_LOGI(TAG, "sad_times: %d", sad_times);

    ESP_LOGI(TAG, "time hour:%d minute:%d second:%d", tm->tm_hour, tm->tm_min, tm->tm_sec);

    switch (current_state)
    {
    case kDeviceStateIdle:
        cry_times = 0;
        sad_times = 0;
        if (have_water == 0)
        {
            SetDeviceState(kDeviceStateDry);
        }
        else if (have_water == 1)
        {
            smile_times += 1;
            if (current_state != previous_state)
            {
                //mydisplay.ShowAnimate(SMILE_GIF);
                if (smile_times <= 1 && !isNightTime())
                {
                    xTaskCreate([](void *arg)
                                {
                    Application& app = *static_cast<Application*>(arg);
                    app.GetAudioService().EnableVoiceProcessing(false);
                    app.PlaySound(Lang::Sounds::P3_DRINK);
                    while (!app.audio_service_.IsIdle()) {
                        vTaskDelay(pdMS_TO_TICKS(100));
                    }
                    app.GetAudioService().EnableVoiceProcessing(true);
                    vTaskDelete(NULL); }, "play_smile", 2048 * 2, this, 3, NULL);
                }
                // else if (smile_times > 1 && smile_times <= 5)
                // {
                // }
                vTaskDelay(pdMS_TO_TICKS(5000));
            }

            else
            {

                // 更新时间显示
                char time_str[16];
                strftime(time_str, sizeof(time_str), "%H:%M:%S", tm);
                //mydisplay.ShowText(time_str);
            }
        }
        break;
    case kDeviceStateWatering:
        break;
    case kDeviceStateDry:
        smile_times = 0;
        sad_times = 0;
        cry_times += 1;
        if (current_state != previous_state)
        {
            //mydisplay.ShowAnimate(CRY_GIF);
        }
        if (have_water == 0)
        {
            if ((cry_times <= 21) && (cry_times % 10 == 1) && !isNightTime())
            {
                xTaskCreate([](void *arg)
                            {
                Application& app = *static_cast<Application*>(arg);
                app.GetAudioService().EnableVoiceProcessing(false);
                app.PlaySound(Lang::Sounds::P3_WATER);
                while (!app.audio_service_.IsIdle()) {
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                app.GetAudioService().EnableVoiceProcessing(true);
                vTaskDelete(NULL); }, "play_cry", 2048 * 2, this, 3, NULL);
            }
        }
        else if (have_water == 1)
        {
            SetDeviceState(kDeviceStateIdle);
        }
        break;
    case kDeviceStateConnecting:
        //mydisplay.ShowText("connect");
        break;
    case kDeviceStateWifiConfiguring:
        //mydisplay.ShowText("wifi");
        break;
    case kDeviceStateStarting:
        //mydisplay.ShowText("start");
        break;
    case kDeviceStateListening:
        if (current_state != previous_state)
        {
            //mydisplay.ShowAnimate(SPEAK_GIF);
        }
        break;
    case kDeviceStateSpeaking:
        if (current_state != previous_state)
        {
            //mydisplay.ShowAnimate(SPEAK_GIF);
        }
        // //mydisplay.ShowText("speak");
        break;
    case kDeviceStateUpgrading:
        //mydisplay.ShowText("update");
        break;
    case kDeviceStateActivating:
        //mydisplay.ShowText("activate");
        break;
    case kDeviceStateAudioTesting:
        //mydisplay.ShowText("au test");
        break;
    case kDeviceStateFatalError:
        //mydisplay.ShowText("error");
        break;
    default:
        break;
    }

    previous_state = current_state;
}