#include "wake_word.h"
#include "assistant.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_timer.h"
#include "model_path.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>

static const char *tag = "wake_word";
static _Atomic(StreamBufferHandle_t) audio_stream;
static atomic_bool playback;
static SemaphoreHandle_t initialized;

void wake_word_playing(bool playing) {
    atomic_store(&playback, playing);
}

void wake_word_feed(const int32_t *stereo, size_t frames) {
    StreamBufferHandle_t stream = atomic_load(&audio_stream);
    if (!stream || assistant_busy() || atomic_load(&playback)) return;
    int16_t mono[128];
    for (size_t pos = 0; pos < frames;) {
        size_t chunk = frames - pos;
        if (chunk > 128) chunk = 128;
        for (size_t i = 0; i < chunk; ++i)
            mono[i] = stereo[2 * (pos + i)] >> 16;
        xStreamBufferSend(stream, mono, chunk * sizeof(mono[0]), 0);
        pos += chunk;
    }
}

static void wake_task(void *arg) {
    srmodel_list_t *models = esp_srmodel_init("model");
    char *name = models ? esp_srmodel_filter(models, "mn", "cn") : NULL;
    const esp_mn_iface_t *recognizer = name ? esp_mn_handle_from_name(name) : NULL;
    model_iface_data_t *model = recognizer ? recognizer->create(name, 4000) : NULL;
    if (!model) {
        ESP_LOGE(tag, "Chinese MultiNet model unavailable");
        xSemaphoreGive(initialized);
        vTaskDelete(NULL);
        return;
    }
    if (recognizer->switch_loader_mode)
        recognizer->switch_loader_mode(model, ESP_MN_LOAD_FROM_FLASH);
    if (esp_mn_commands_alloc(recognizer, model) != ESP_OK ||
        esp_mn_commands_add(1, "gou dan") != ESP_OK ||
        esp_mn_commands_update() != NULL) {
        ESP_LOGE(tag, "Could not register gou dan");
        xSemaphoreGive(initialized);
        vTaskDelete(NULL);
        return;
    }
    size_t frame_bytes = recognizer->get_samp_chunksize(model) * sizeof(int16_t);
    int16_t *frame = heap_caps_malloc(frame_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    StreamBufferHandle_t stream = xStreamBufferCreate(frame_bytes * 4, frame_bytes);
    if (!frame || !stream) {
        free(frame);
        if (stream) vStreamBufferDelete(stream);
        ESP_LOGE(tag, "Insufficient memory for wake-word audio");
        xSemaphoreGive(initialized);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(tag, "Listening locally for 'gou dan' (%s)", name);
    atomic_store(&audio_stream, stream);
    xSemaphoreGive(initialized);
    size_t received = 0;
    int64_t cooldown = 0;
    for (;;) {
        size_t n = xStreamBufferReceive(stream, (uint8_t *)frame + received,
                                        frame_bytes - received, pdMS_TO_TICKS(80));
        if (!n || assistant_busy() || atomic_load(&playback) ||
            esp_timer_get_time() < cooldown) {
            if (received) recognizer->clean(model);
            received = 0;
            continue;
        }
        received += n;
        if (received != frame_bytes) continue;
        received = 0;
        esp_mn_state_t state = recognizer->detect(model, frame);
        if (state == ESP_MN_STATE_DETECTED) {
            esp_mn_results_t *result = recognizer->get_results(model);
            if (result && result->num && result->command_id[0] == 1) {
                ESP_LOGI(tag, "Wake word detected");
                cooldown = esp_timer_get_time() + 4000000;
                assistant_trigger();
            }
            recognizer->clean(model);
        } else if (state == ESP_MN_STATE_TIMEOUT) {
            recognizer->clean(model);
        }
    }
}

void wake_word_start(void) {
    initialized = xSemaphoreCreateBinary();
    if (!initialized ||
        xTaskCreatePinnedToCore(wake_task, "wake_word", 6144, NULL, 1, NULL, 0) != pdPASS) {
        ESP_LOGE(tag, "Could not start wake-word task");
        return;
    }
    if (xSemaphoreTake(initialized, pdMS_TO_TICKS(12000)) != pdTRUE)
        ESP_LOGW(tag, "Model startup took too long; continuing multimedia startup");
}
