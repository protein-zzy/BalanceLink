#include "assistant.h"
#include "expressions.h"
#include "voice_gate.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "esp_wifi.h"
#ifndef CAR_PLAN_LOG_ONLY
#include "driver/uart.h"
#endif
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include <stdatomic.h>

#define JPEG_MAX (128 * 1024)
#define MIC_SAMPLES (VOICE_RATE * 20U)
#define PRE_ROLL (VOICE_RATE / 5U)
#define REPLY_MAX (24000 * 2 * 15)
#define READY BIT0
static const char *tag = "assistant";
static EventGroupHandle_t network;
static TaskHandle_t worker;
static QueueHandle_t audio;
static atomic_bool busy;
static int16_t *mic;
static SemaphoreHandle_t mic_lock;
static unsigned mic_count;
static int16_t *pre_roll;
static unsigned pre_pos, pre_count;
static voice_gate_t voice;
static bool phrase_done;
static atomic_uint dialogue_epoch;
static atomic_uint playback_epoch;
static atomic_bool reply_pending;
static atomic_bool manual_turn;
static atomic_bool recording;
#ifndef CAR_PLAN_LOG_ONLY
static bool uart_ready;
#endif
static char endpoint[256] = "http://192.168.137.1:8765/v1/assist";
static char token[96];
typedef struct { int16_t *pcm; size_t samples; unsigned epoch; face_t next, effect; } reply_t;
static face_t playback_next, playback_effect;

static void reaction(unsigned epoch, face_t next, face_t effect) {
    if (epoch==atomic_load(&dialogue_epoch)) {
        face_set(next);
        face_once(effect);
    }
}

bool assistant_busy(void) {
    return atomic_load(&busy) || (atomic_load(&dialogue_epoch) & 1U);
}

void assistant_trigger(void) {
    if (worker && !assistant_busy()) {
        atomic_store(&manual_turn, true);
        xTaskNotifyGive(worker);
    }
}

void assistant_toggle_dialogue(void) {
    if (!worker) {
        ESP_LOGW(tag, "Complete Wi-Fi setup before starting a dialogue");
        return;
    }
    unsigned epoch = atomic_fetch_add(&dialogue_epoch, 1) + 1;
    face_reset();
    ESP_LOGI(tag, "BOOT dialogue %s", epoch & 1U ? "on" : "off");
    xTaskNotifyGive(worker);
}

void assistant_mic(const int32_t *stereo, size_t frames) {
    if (!frames || !atomic_load(&recording)) return;
    xSemaphoreTake(mic_lock, portMAX_DELAY);
    if (!atomic_load(&recording)) {
        xSemaphoreGive(mic_lock);
        return;
    }
    unsigned magnitude = 0;
    for (size_t i = 0; i < frames; ++i) {
        int sample = stereo[i * 2] >> 16;
        magnitude += abs(sample);
    }
    bool was_speaking = voice.speaking;
    phrase_done = voice_gate_feed(&voice, magnitude / frames, frames);
    if (!was_speaking && voice.speaking) {
        unsigned oldest = (pre_pos + PRE_ROLL - pre_count) % PRE_ROLL;
        for (unsigned i = 0; i < pre_count; ++i)
            mic[mic_count++] = pre_roll[(oldest + i) % PRE_ROLL];
    }
    for (size_t i = 0; i < frames; ++i) {
        int16_t sample = stereo[i * 2] >> 16;
        if (voice.speaking) {
            if (mic_count < MIC_SAMPLES) mic[mic_count++] = sample;
        } else {
            pre_roll[pre_pos] = sample;
            pre_pos = (pre_pos + 1) % PRE_ROLL;
            if (pre_count < PRE_ROLL) ++pre_count;
        }
    }
    xSemaphoreGive(mic_lock);
}

bool assistant_audio_take(int16_t **pcm, size_t *samples) {
    reply_t reply;
    if (!audio || xQueueReceive(audio, &reply, 0) != pdTRUE) return false;
    if (reply.epoch != atomic_load(&dialogue_epoch)) {
        free(reply.pcm);
        atomic_store(&reply_pending, false);
        return false;
    }
    atomic_store(&playback_epoch, reply.epoch);
    playback_next=reply.next;
    playback_effect=reply.effect;
    face_set(FACE_SPEAK);
    *pcm = reply.pcm;
    *samples = reply.samples;
    return true;
}

bool assistant_audio_valid(void) {
    return atomic_load(&playback_epoch) == atomic_load(&dialogue_epoch);
}

void assistant_audio_finished(bool completed) {
    reaction(atomic_load(&playback_epoch),playback_next,completed?playback_effect:FACE_ERROR);
    atomic_store(&reply_pending, false);
}

typedef struct { char action; unsigned ms; } step_t;
typedef struct { char plan[64]; face_t expression; bool pcm; } response_t;

static esp_err_t receive_header(esp_http_client_event_t *event) {
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        response_t *response = event->user_data;
        if (!strcasecmp(event->header_key, "X-Car-Plan")) {
            size_t size = strlen(event->header_value);
            if (size < sizeof(response->plan))
                memcpy(response->plan, event->header_value, size + 1);
            else
                response->plan[0] = 0;
        }
        if (!strcasecmp(event->header_key, "Content-Type"))
            response->pcm = !strcasecmp(event->header_value, "application/x-pcm-s16le");
        if (!strcasecmp(event->header_key, "X-Car-Expression"))
            response->expression = face_reply(event->header_value);
    }
    return ESP_OK;
}

#ifndef CAR_PLAN_LOG_ONLY
static bool uart_command(char action, char expected) {
    if (!uart_ready) return false;
    uart_flush_input(UART_NUM_1);
    char cmd[] = {'A', 'I', action, '\n'};
    if (uart_write_bytes(UART_NUM_1, cmd, sizeof(cmd)) != sizeof(cmd)) return false;
    for (unsigned elapsed = 0; elapsed < 100; ++elapsed) {
        uint8_t answer;
        if (uart_read_bytes(UART_NUM_1, &answer, 1, pdMS_TO_TICKS(10)) == 1) {
            if (answer == expected) return true;
            if (answer == '!') return false;
        }
    }
    return false;
}
#endif

static bool execute_plan(const char *p, unsigned epoch) {
    step_t steps[5];
    unsigned count = 0;
    while (*p) {
        if (count == 5 || !strchr("FBLRN", *p) || p[1] != ':') goto invalid;
        char action = *p;
        p += 2;
        unsigned ms = 0, digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 3) {
            ms = ms * 10 + *p++ - '0';
            ++digits;
        }
        if (!digits || ms < 20 || ms > 200 || (*p && *p != ',')) goto invalid;
        steps[count++] = (step_t){action, ms};
        if (*p && !*++p) goto invalid;
    }
    if (!count || epoch != atomic_load(&dialogue_epoch)) return false;
#ifdef CAR_PLAN_LOG_ONLY
    ESP_LOGI(tag, "PLAN TEST accepted %u step(s); STM32 UART disabled", count);
    for (unsigned i = 0; i < count; ++i)
        ESP_LOGI(tag, "PLAN TEST step %u: AI%c, %u ms", i + 1, steps[i].action, steps[i].ms);
#else
    for (unsigned i = 0; i < count; ++i) {
        if (epoch != atomic_load(&dialogue_epoch)) return false;
        if (!uart_command(steps[i].action, '@')) {
            ESP_LOGW(tag, "STM32 rejected or did not acknowledge step %u", i + 1);
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(steps[i].ms));
        if (!uart_command('N', '@')) return false;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
#endif
    return true;
invalid:
    ESP_LOGW(tag, "Invalid action plan discarded");
    return false;
}

static bool capture_phrase(uint8_t *packet, unsigned epoch, size_t *jpeg, size_t *samples) {
    mic = (int16_t *)(packet + 8 + JPEG_MAX);
    pre_roll = mic + MIC_SAMPLES;
    mic_count = pre_pos = pre_count = 0;
    voice = (voice_gate_t){0};
    phrase_done = false;
    ESP_LOGI(tag, "Listening for speech");
    vTaskDelay(pdMS_TO_TICKS(150));
    atomic_store(&recording, true);
    bool captured = false;
    int64_t idle_deadline = esp_timer_get_time() + 15000000;
    while (epoch == atomic_load(&dialogue_epoch)) {
        xSemaphoreTake(mic_lock, portMAX_DELAY);
        bool ready = phrase_done;
        bool speaking = voice.speaking;
        bool full = mic_count == MIC_SAMPLES;
        xSemaphoreGive(mic_lock);
        if (full || (!speaking && !(epoch & 1U) && esp_timer_get_time() > idle_deadline))
            break;
        if (ready) {
            /* Keep recording while the fresh camera frame arrives at the end of the turn. */
            if (!camera_snapshot(packet + 8, JPEG_MAX, jpeg)) {
                *jpeg = 0;
                ESP_LOGI(tag, "Uploading audio without a camera frame");
            }
            xSemaphoreTake(mic_lock, portMAX_DELAY);
            if (phrase_done && mic_count < MIC_SAMPLES) {
                *samples = mic_count;
                atomic_store(&recording, false);
                captured = true;
            }
            xSemaphoreGive(mic_lock);
            if (captured) break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    atomic_store(&recording, false);
    xSemaphoreTake(mic_lock, portMAX_DELAY);
    xSemaphoreGive(mic_lock);
    return captured && epoch == atomic_load(&dialogue_epoch);
}

static face_t exchange(unsigned epoch, bool manual, face_t waiting) {
    static bool connection_error;
    face_t next=epoch & 1U ? FACE_LISTEN : FACE_IDLE;
    if (!(xEventGroupGetBits(network) & READY)) {
        if (!connection_error) reaction(epoch,FACE_IDLE,FACE_ERROR);
        connection_error=true;
        ESP_LOGW(tag, "Wi-Fi disconnected");
        vTaskDelay(pdMS_TO_TICKS(1000));
        return next;
    }
    connection_error=false;
    uint8_t *packet = heap_caps_malloc(8 + JPEG_MAX + (MIC_SAMPLES + PRE_ROLL) * 2,
                                        MALLOC_CAP_SPIRAM);
    if (!packet) {
        reaction(epoch,next,FACE_ERROR);
        vTaskDelay(pdMS_TO_TICKS(1000));
        return next;
    }
    atomic_store(&busy, true);
    face_set(waiting);
    bool complete=false;
    size_t jpeg = 0, samples = 0;
    uint8_t *pcm_data = packet + 8 + JPEG_MAX;
#ifdef CAR_PLAN_LOG_ONLY
    if (manual) {
        samples = VOICE_RATE / 5;
        memset(pcm_data, 0, samples * 2);
        ESP_LOGI(tag, "PLAN TEST sending synthetic upload");
    } else
#else
    (void)manual;
#endif
    if (!capture_phrase(packet, epoch, &jpeg, &samples)) goto done;
    face_set(FACE_THINK);
    ESP_LOGI(tag, "Phrase ended: %u audio samples, %u JPEG bytes",
             (unsigned)samples, (unsigned)jpeg);
    memmove(packet + 8 + jpeg, pcm_data, samples * 2);
    uint32_t sizes[] = {jpeg, samples * 2};
    memcpy(packet, sizes, sizeof(sizes));
    response_t response = {0};
    esp_http_client_config_t cfg = {
        .url = endpoint, .method = HTTP_METHOD_POST, .timeout_ms = 45000,
        .disable_auto_redirect = true, .event_handler = receive_header, .user_data = &response};
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) goto done;
    esp_http_client_set_header(http, "Content-Type", "application/x-car-media");
    if (token[0]) esp_http_client_set_header(http, "X-Car-Token", token);
    int length = 8 + jpeg + samples * 2;
    if (esp_http_client_open(http, length) == ESP_OK) {
        int offset = 0;
        while (offset < length) {
            int n = esp_http_client_write(http, (char *)packet + offset, length - offset);
            if (n <= 0) break;
            offset += n;
        }
        if (offset == length) {
            int64_t size = esp_http_client_fetch_headers(http);
            int status = esp_http_client_get_status_code(http);
            ESP_LOGI(tag, "HTTP %d, reply length %lld", status, (long long)size);
            if (status == 200 && (!size || response.pcm) && size >= 0 && size <= REPLY_MAX && size % 2 == 0) {
                int16_t *pcm = size ? heap_caps_malloc(size, MALLOC_CAP_SPIRAM) : NULL;
                if ((!size || (pcm && esp_http_client_read_response(http, (char *)pcm, size) == size)) &&
                    epoch == atomic_load(&dialogue_epoch)) {
                    face_t selected=response.expression;
                    face_t effect=selected!=FACE_NONE && !face_loops(selected)?selected:FACE_SUCCESS;
                    if (response.plan[0] && token[0]) {
                        face_set(FACE_BUSY);
                        if (!execute_plan(response.plan, epoch)) {effect=FACE_ERROR;selected=FACE_NONE;}
                    }
                    if (face_loops(selected)) next=selected;
                    if (pcm && epoch == atomic_load(&dialogue_epoch)) {
                        reply_t reply = {pcm, size / 2, epoch, next, effect};
                        atomic_store(&reply_pending, true);
                        if (xQueueSend(audio, &reply, 0) == pdTRUE) {pcm=NULL;complete=true;}
                        else atomic_store(&reply_pending, false);
                    } else if (!pcm) {
                        reaction(epoch,next,effect);
                        complete=true;
                    }
                }
                free(pcm);
            }
        }
    }
    esp_http_client_cleanup(http);
done:
    if (!complete) reaction(epoch,next,FACE_ERROR);
    atomic_store(&busy, false);
    free(packet);
    return next;
}

static void interact(void *arg) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        unsigned epoch = atomic_load(&dialogue_epoch);
        bool manual = atomic_exchange(&manual_turn, false);
        if (!(epoch & 1U) && !manual) continue;
        face_once(FACE_WAKE);
        face_t waiting=FACE_LISTEN;
        do {
            while (atomic_load(&reply_pending) && epoch == atomic_load(&dialogue_epoch))
                vTaskDelay(pdMS_TO_TICKS(30));
            if (epoch != atomic_load(&dialogue_epoch)) break;
            waiting=exchange(epoch, manual, waiting);
        } while ((epoch & 1U) && epoch == atomic_load(&dialogue_epoch));
    }
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == IP_EVENT) {
        ip_event_got_ip_t *ip = data;
        ESP_LOGI(tag, "Wi-Fi address " IPSTR, IP2STR(&ip->ip_info.ip));
        xEventGroupSetBits(network, READY);
    } else {
        xEventGroupClearBits(network, READY);
        esp_wifi_connect();
    }
}

static esp_err_t setup_page(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req,
        "<!doctype html><meta name=viewport content='width=device-width'>"
        "<meta charset=utf-8><title>小车配网</title><h1>小车配网</h1>"
        "<form method=post action=/save>"
        "<p>Wi-Fi 名称 <input name=ssid required maxlength=32></p>"
        "<p>Wi-Fi 密码 <input name=password type=password maxlength=63></p>"
        "<p>服务地址 <input name=endpoint required maxlength=255 inputmode=url "
        "value='http://192.168.137.1:8765/v1/assist' size=34></p>"
        "<p>设备令牌（可选） <input name=token type=password maxlength=95></p>"
        "<button>保存并重启</button></form>");
}

static int unhex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool field(char *form, const char *key, char *out, size_t capacity) {
    size_t k = strlen(key);
    for (char *p = form; p && *p; ) {
        char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        if ((size_t)(end - p) > k && p[k] == '=' && !strncmp(p, key, k)) {
            size_t count = 0;
            for (p += k + 1; p < end; ++p) {
                int v = (unsigned char)*p;
                if (v == '+') v = ' ';
                else if (v == '%') {
                    if (end - p < 3 || unhex(p[1]) < 0 || unhex(p[2]) < 0) return false;
                    v = 16 * unhex(p[1]) + unhex(p[2]);
                    p += 2;
                }
                if (!v || count >= capacity - 1) return false;
                out[count++] = v;
            }
            out[count] = 0;
            return true;
        }
        p = *end ? end + 1 : NULL;
    }
    return false;
}

static esp_err_t save_setup(httpd_req_t *req) {
    char form[1600], ssid[33], password[64], url[256], secret[96];
    if (req->content_len >= sizeof(form)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Form too large");
    size_t used = 0;
    while (used < req->content_len) {
        int n = httpd_req_recv(req, form + used, req->content_len - used);
        if (n <= 0) return ESP_FAIL;
        used += n;
    }
    form[used] = 0;
    if (!field(form, "ssid", ssid, sizeof(ssid)) || !ssid[0] ||
        !field(form, "password", password, sizeof(password)) ||
        (password[0] && strlen(password) < 8) ||
        !field(form, "endpoint", url, sizeof(url)) || strncmp(url, "http://", 7) ||
        !url[7] || strpbrk(url, "\r\n\t @?#") ||
        !field(form, "token", secret, sizeof(secret)) || strpbrk(secret, "\r\n"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Check SSID, Wi-Fi password and http:// endpoint");
    nvs_handle_t nvs;
    if (nvs_open("car_ai", NVS_READWRITE, &nvs) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage unavailable");
    esp_err_t err = nvs_set_str(nvs, "ssid", ssid);
    if (!err) err = nvs_set_str(nvs, "password", password);
    if (!err) err = nvs_set_str(nvs, "endpoint", url);
    if (!err) err = nvs_set_str(nvs, "token", secret);
    if (!err) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    httpd_resp_sendstr(req, "Saved. Restarting...");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

static void start_setup(void) {
    esp_netif_create_default_wifi_ap();
    wifi_config_t ap = {.ap = {.ssid = "Car-Setup", .max_connection = 1, .authmode = WIFI_AUTH_WPA2_PSK}};
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "%08lx", (unsigned long)esp_random());
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    const httpd_uri_t get = {.uri = "/", .method = HTTP_GET, .handler = setup_page};
    const httpd_uri_t post = {.uri = "/save", .method = HTTP_POST, .handler = save_setup};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &post));
    ESP_LOGI(tag, "Setup Wi-Fi: Car-Setup password: %s page: http://192.168.4.1", ap.ap.password);
}

void assistant_start(bool setup) {
#ifdef CAR_PLAN_LOG_ONLY
    ESP_LOGI(tag, "PLAN TEST active; STM32 UART disabled");
#else
    uart_config_t serial = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    uart_ready = uart_param_config(UART_NUM_1, &serial) == ESP_OK &&
        uart_set_pin(UART_NUM_1, 21, 14, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK &&
        uart_driver_install(UART_NUM_1, 1024, 0, 0, NULL, 0) == ESP_OK;
#endif
    if (nvs_flash_init() != ESP_OK) {
        ESP_LOGE(tag, "NVS unavailable");
        return;
    }
    char ssid[33] = "", password[64] = "";
    nvs_handle_t nvs;
    if (nvs_open("car_ai", NVS_READONLY, &nvs) == ESP_OK) {
        size_t n = sizeof(ssid);
        nvs_get_str(nvs, "ssid", ssid, &n);
        n = sizeof(password); nvs_get_str(nvs, "password", password, &n);
        n = sizeof(endpoint); nvs_get_str(nvs, "endpoint", endpoint, &n);
        n = sizeof(token); nvs_get_str(nvs, "token", token, &n);
        nvs_close(nvs);
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    if (setup || !ssid[0]) {
        start_setup();
#ifndef CAR_PLAN_LOG_ONLY
        ESP_LOGI(tag, "STM32 UART link: %s", uart_command('P', '?') ? "OK" : "no reply");
#endif
        return;
    }
    network = xEventGroupCreate();
    audio = xQueueCreate(1, sizeof(reply_t));
    mic_lock = xSemaphoreCreateMutex();
    if (!network || !audio || !mic_lock) return;
    esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    wifi_config_t sta = {0};
    memcpy(sta.sta.ssid, ssid, strlen(ssid));
    memcpy(sta.sta.password, password, strlen(password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_connect();
    if (xTaskCreate(interact, "assistant", 8192, NULL, 3, &worker) != pdPASS)
        ESP_LOGE(tag, "Could not start upload task");
}
