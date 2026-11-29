#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/rmt_tx.h"
#include "driver/i2s_std.h"
#include "assistant.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"
#define MAX_TRACKS 128
#define INPUT_SIZE 8192
#define MIC_LR_GPIO GPIO_NUM_15
void player_media_mount(void);
void camera_start(void);
void sd_export_start(void);
static char *tracks[MAX_TRACKS];
static unsigned track_count;
static void usb_task(void *arg) {
  usb_host_config_t host = {.intr_flags = ESP_INTR_FLAG_LOWMED,
                            .peripheral_map = 1};
  ESP_ERROR_CHECK(usb_host_install(&host));
  camera_start();
  for (;;) {
    uint32_t flags;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
  }
}
static void onboard_led_off(void) {
  rmt_channel_handle_t channel;
  rmt_encoder_handle_t encoder;
  rmt_tx_channel_config_t config={.gpio_num=48,.clk_src=RMT_CLK_SRC_DEFAULT,.resolution_hz=10000000,.mem_block_symbols=64,.trans_queue_depth=1};
  ESP_ERROR_CHECK(rmt_new_tx_channel(&config,&channel));
  rmt_copy_encoder_config_t enc={};
  ESP_ERROR_CHECK(rmt_new_copy_encoder(&enc,&encoder));
  ESP_ERROR_CHECK(rmt_enable(channel));
  rmt_symbol_word_t symbols[25]={0};
  for(int i=0;i<24;i++) {symbols[i].level0=1;symbols[i].duration0=3;symbols[i].level1=0;symbols[i].duration1=9;}
  symbols[24].duration0=1000;symbols[24].duration1=1000;
  rmt_transmit_config_t tx={.loop_count=0};
  ESP_ERROR_CHECK(rmt_transmit(channel,encoder,symbols,sizeof(symbols),&tx));
  ESP_ERROR_CHECK(rmt_tx_wait_all_done(channel,1000));
  ESP_ERROR_CHECK(rmt_disable(channel));
  ESP_ERROR_CHECK(rmt_del_channel(channel));
  ESP_ERROR_CHECK(rmt_del_encoder(encoder));
}
static esp_err_t mount_sd(sdmmc_card_t **card, int width, int frequency) {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.max_freq_khz = frequency;
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = width;
  slot.clk = 2;
  slot.cmd = 41;
  slot.d0 = 42;
  slot.d1 = 40;
  slot.d2 = 39;
  slot.d3 = 1;
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  const esp_vfs_fat_mount_config_t mount = {
      .format_if_mount_failed = false, .max_files = 6};
  return esp_vfs_fat_sdmmc_mount("/sd", &host, &slot, &mount, card);
}
static void scan(const char *path, int depth) {
  if (depth > 4 || track_count == MAX_TRACKS)
    return;
  DIR *dir = opendir(path);
  if (!dir)
    return;
  struct dirent *entry;
  while (track_count < MAX_TRACKS && (entry = readdir(dir))) {
    if (entry->d_name[0] == '.')
      continue;
    char full[768];
    int n = snprintf(full, sizeof(full), "%s/%s", path, entry->d_name);
    if (n < 0 || n >= sizeof(full))
      continue;
    struct stat st;
    if (stat(full, &st))
      continue;
    if (S_ISDIR(st.st_mode))
      scan(full, depth + 1);
    else {
      const char *ext = strrchr(full, '.');
      if (ext && !strcasecmp(ext, ".mp3")) {
        char *name = strdup(full);
        if (name)
          tracks[track_count++] = name;
      }
    }
  }
  closedir(dir);
}
static int compare(const void *a, const void *b) {
  return strcasecmp(*(char *const *)a, *(char *const *)b);
}
static void stop(FILE **file, i2s_chan_handle_t tx, int *rate) {
  if (*file) {
    fclose(*file);
    *file = NULL;
  }
  if (*rate) {
    i2s_channel_disable(tx);
    *rate = 0;
  }
}
static void audio_task(void *arg) {
  mp3dec_t *decoder = calloc(1, sizeof(mp3dec_t));
  int16_t *pcm = malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * 2),
          *stereo = malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * 2);
  uint8_t *input = malloc(INPUT_SIZE);
  assert(decoder && pcm && stereo && input);
  i2s_chan_handle_t tx;
  i2s_chan_config_t chan =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan.dma_desc_num = 8;
  chan.dma_frame_num = 256;
  ESP_ERROR_CHECK(i2s_new_channel(&chan, &tx, NULL));
  i2s_std_config_t cfg = {.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
                          .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                              I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
                          .gpio_cfg = {.mclk = I2S_GPIO_UNUSED,
                                       .bclk = 4,
                                       .ws = 5,
                                       .dout = 6,
                                       .din = I2S_GPIO_UNUSED}};
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &cfg));
  FILE *file = NULL;
  int rate = 0;
  unsigned index = 0, frames = 0;
  size_t used = 0;
  bool eof = false;
  sdmmc_card_t *card = NULL;
  int64_t sd_retry_at = 0;
  static const int sd_width[] = {4, 4, 1};
  static const int sd_clock[] = {SDMMC_FREQ_HIGHSPEED, SDMMC_FREQ_DEFAULT, SDMMC_FREQ_DEFAULT};
  unsigned sd_mode = 0;
  for (;;) {
    int16_t *reply;
    size_t reply_samples;
    if (assistant_audio_take(&reply, &reply_samples)) {
      if (rate) ESP_ERROR_CHECK(i2s_channel_disable(tx));
      i2s_std_clk_config_t voice = I2S_STD_CLK_DEFAULT_CONFIG(24000);
      ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(tx, &voice));
      ESP_ERROR_CHECK(i2s_channel_enable(tx));
      size_t offset = 0;
      while (offset < reply_samples && assistant_audio_valid()) {
        size_t chunk = reply_samples - offset;
        if (chunk > 256) chunk = 256;
        for (size_t i = 0; i < chunk; ++i)
          stereo[2*i] = stereo[2*i+1] = reply[offset+i] / 4;
        size_t written;
        if (i2s_channel_write(tx, stereo, chunk * 4, &written, 500) != ESP_OK || !written) break;
        offset += written / 4;
      }
      free(reply);
      vTaskDelay(pdMS_TO_TICKS(100));
      assistant_audio_finished(offset == reply_samples);
      rate = 24000;
      continue;
    }
    if (!card && esp_timer_get_time() >= sd_retry_at) {
      esp_err_t err = mount_sd(&card, sd_width[sd_mode], sd_clock[sd_mode]);
      if (err == ESP_OK) {
        ESP_LOGI("sd", "Mounted using %d-bit at %d kHz maximum", sd_width[sd_mode], sd_clock[sd_mode]);
        sdmmc_card_print_info(stdout, card);
        sd_export_start();
        mkdir("/sd/music", 0775);
        mkdir("/sd/IPS", 0775);
        player_media_mount();
        scan("/sd/music", 0);
        qsort(tracks, track_count, sizeof(tracks[0]), compare);
        ESP_LOGI("music", "SD mounted: %u MP3 tracks", track_count);
      } else {
        card = NULL;
        ESP_LOGW("sd", "Mount failed in %d-bit at %d kHz: %s", sd_width[sd_mode], sd_clock[sd_mode], esp_err_to_name(err));
        sd_mode = (sd_mode + 1) % (sizeof sd_width / sizeof sd_width[0]);
        sd_retry_at = esp_timer_get_time() + 3000000;
      }
    }
    if (!track_count || assistant_busy()) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    if (!file) {
      file = fopen(tracks[index], "rb");
      if (!file) {
        ESP_LOGW("music", "Cannot open %s", tracks[index]);
        index = (index + 1) % track_count;
        vTaskDelay(pdMS_TO_TICKS(200));
        continue;
      }
      setvbuf(file, NULL, _IOFBF, 4096);
      mp3dec_init(decoder);
      used = 0;
      eof = false;
      frames = 0;
      uint8_t id3[10];
      size_t n = fread(id3, 1, 10, file);
      if (n == 10 && !memcmp(id3, "ID3", 3)) {
        long offset = 10 + ((id3[6] & 127) << 21) + ((id3[7] & 127) << 14) +
                      ((id3[8] & 127) << 7) + (id3[9] & 127) +
                      (id3[5] & 0x10 ? 10 : 0);
        fseek(file, offset, SEEK_SET);
      } else
        rewind(file);
      ESP_LOGI("music", "PLAY %u/%u: %s (SD streaming)",
               index + 1, track_count, tracks[index]);
    }
    if (!eof && used < INPUT_SIZE) {
      size_t n = fread(input + used, 1, INPUT_SIZE - used, file);
      used += n;
      if (feof(file) || ferror(file) || !n)
        eof = true;
    }
    if (!used) {
      stop(&file, tx, &rate);
      index = (index + 1) % track_count;
      continue;
    }
    mp3dec_frame_info_t info;
    int samples = mp3dec_decode_frame(decoder, input, used, pcm, &info);
    size_t consumed = info.frame_bytes > 0 ? info.frame_bytes : used;
    memmove(input, input + consumed, used - consumed);
    used -= consumed;
    if (!samples) {
      vTaskDelay(1);
      continue;
    }
    if (rate != info.hz) {
      if (rate)
        ESP_ERROR_CHECK(i2s_channel_disable(tx));
      i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(info.hz);
      ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(tx, &clk));
      ESP_ERROR_CHECK(i2s_channel_enable(tx));
      rate = info.hz;
      ESP_LOGI("music", "Decoded format %d Hz, %d channels", rate,
               info.channels);
    }
    for (int i = 0; i < samples; i++) {
      int value =
          info.channels == 2 ? ((int)pcm[2 * i] + pcm[2 * i + 1]) / 2 : pcm[i];
      stereo[2 * i] = stereo[2 * i + 1] = value * 10 / 100;
    }
    size_t offset = 0, total = samples * 4;
    while (offset < total) {
      size_t written = 0;
      esp_err_t err = i2s_channel_write(tx, (uint8_t *)stereo + offset,
                                        total - offset, &written, 500);
      if (err != ESP_OK || !written)
        break;
      offset += written;
    }
    if (++frames % 400 == 0)
      ESP_LOGI("music", "SD track %u: %u decoded frames", index + 1, frames);
  }
}
static void mic_task(void *arg) {
  i2s_chan_handle_t rx = NULL;
  i2s_chan_config_t channel =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  const i2s_std_config_t config = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
          I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = 8, .ws = 16,
                   .dout = I2S_GPIO_UNUSED, .din = 7}};
  esp_err_t err = gpio_set_level(MIC_LR_GPIO, 0);
  if (err == ESP_OK)
    err = gpio_set_direction(MIC_LR_GPIO, GPIO_MODE_OUTPUT);
  if (err == ESP_OK)
    err = i2s_new_channel(&channel, NULL, &rx);
  if (err == ESP_OK)
    err = i2s_channel_init_std_mode(rx, &config);
  if (err == ESP_OK)
    err = i2s_channel_enable(rx);
  if (err != ESP_OK) {
    ESP_LOGE("mic", "I2S1 setup failed: %s", esp_err_to_name(err));
    if (rx)
      i2s_del_channel(rx);
    vTaskDelete(NULL);
    return;
  }

  ESP_LOGI("mic", "I2S1 RX 16000 Hz: BCLK=8 WS=16 DATA=7 L/R GPIO%d=LOW", MIC_LR_GPIO);
  int32_t samples[256];
  unsigned frames = 0, peak_left = 0, peak_right = 0;
  TickType_t last_report = xTaskGetTickCount();
  for (;;) {
    size_t bytes = 0;
    err = i2s_channel_read(rx, samples, sizeof(samples), &bytes, 200);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT)
      ESP_LOGW("mic", "I2S1 read: %s", esp_err_to_name(err));
    unsigned count = bytes / (2 * sizeof(samples[0]));
    assistant_mic(samples, count);
    for (unsigned i = 0; i < count; ++i) {
      int left = samples[2 * i] >> 16;
      int right = samples[2 * i + 1] >> 16;
      unsigned left_level = abs(left), right_level = abs(right);
      if (left_level > peak_left)
        peak_left = left_level;
      if (right_level > peak_right)
        peak_right = right_level;
    }
    frames += count;
    TickType_t now = xTaskGetTickCount();
    if (now - last_report >= pdMS_TO_TICKS(2000)) {
      ESP_LOGI("mic", "frames=%u peak left=%u right=%u",
               frames, peak_left, peak_right);
      frames = peak_left = peak_right = 0;
      last_report = now;
    }
    if (err != ESP_OK && bytes == 0)
      vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void audio_start(void) {
  onboard_led_off();
  if (xTaskCreate(mic_task, "mic", 4096, NULL, 2, NULL) != pdPASS)
    ESP_LOGE("mic", "Could not start I2S1 capture task");
  assert(xTaskCreate(usb_task, "usb_host", 4096, NULL, 3, NULL) == pdPASS);
  assert(xTaskCreatePinnedToCore(audio_task, "sd_music", 32768, NULL, 5, NULL,
                                 1) == pdPASS);
}



