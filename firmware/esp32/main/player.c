#include "driver/gpio.h"
#include "assistant.h"
#include "expressions.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <dirent.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
static SemaphoreHandle_t done;
void audio_start(void);
void camera_mode(bool enabled);
bool camera_copy(uint8_t *dest,uint32_t *sequence);
static bool transferred(esp_lcd_panel_io_handle_t io,
                        esp_lcd_panel_io_event_data_t *event, void *arg) {
  BaseType_t wake = pdFALSE;
  xSemaphoreGiveFromISR(done, &wake);
  return wake == pdTRUE;
}
static SemaphoreHandle_t media_lock;
static TaskHandle_t screen_task;
void player_wake_display(void) { if (screen_task) xTaskNotifyGive(screen_task); }
static atomic_uint button_presses;
#define MODE_BUTTON_GPIO GPIO_NUM_13

static void mode_button_task(void *arg) {
  int stable = gpio_get_level(MODE_BUTTON_GPIO);
  int previous = stable;
  int64_t pressed_at = 0;
  int boot_stable = gpio_get_level(GPIO_NUM_0);
  int boot_previous = boot_stable;
  int64_t boot_changed = esp_timer_get_time();
  int64_t changed = esp_timer_get_time();
  for (;;) {
    int level = gpio_get_level(MODE_BUTTON_GPIO);
    int64_t now = esp_timer_get_time();
    int boot = gpio_get_level(GPIO_NUM_0);
    if (boot != boot_previous) {
      boot_previous = boot;
      boot_changed = now;
    }
    if (boot != boot_stable && now - boot_changed >= 30000) {
      boot_stable = boot;
      if (boot_stable == 0) assistant_toggle_dialogue();
    }
    if (level != previous) {
      previous = level;
      changed = now;
    }
    if (level != stable && now - changed >= 30000) {
      stable = level;
      if (stable == 0) {
        pressed_at = now;
      } else if (pressed_at) {
        if (now - pressed_at >= 700000) {
          assistant_trigger();
        } else {
          atomic_fetch_add(&button_presses, 1);
          xTaskNotifyGive(screen_task);
        }
        pressed_at = 0;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
static char *media[128];
static unsigned media_count, media_index, frame_index;
static FILE *media_file;
static uint32_t media_header[4];
static void close_media(void) {
  if (media_file)
    fclose(media_file);
  media_file = NULL;
  frame_index = 0;
}
static void find_media(const char *path, int depth) {
  if (depth > 4 || media_count >= 128)
    return;
  DIR *dir = opendir(path);
  if (!dir)
    return;
  struct dirent *entry;
  while (media_count < 128 && (entry = readdir(dir))) {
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
      find_media(full, depth + 1);
    else {
      const char *ext = strrchr(full, '.');
      if (ext && !strcasecmp(ext, ".anm") && !face_reserved_file(entry->d_name)) {
        char *name = strdup(full);
        if (name)
          media[media_count++] = name;
      }
    }
  }
  closedir(dir);
}
static int sort_media(const void *a, const void *b) {
  return strcasecmp(*(char *const *)a, *(char *const *)b);
}
void player_media_unmount(void) {
  xSemaphoreTake(media_lock, portMAX_DELAY);
  close_media();
  face_media(false);
  for (unsigned i = 0; i < media_count; i++)
    free(media[i]);
  media_count = 0;
  media_index = 0;
  xSemaphoreGive(media_lock);
}
void player_media_mount(void) {
  player_media_unmount();
  xSemaphoreTake(media_lock, portMAX_DELAY);
  find_media("/sd/IPS", 0);
  face_media(true);
  qsort(media, media_count, sizeof(media[0]), sort_media);
  ESP_LOGI("player", "SD visuals: %u files", media_count);
  xSemaphoreGive(media_lock);
  xTaskNotifyGive(screen_task);
}
void app_main(void) {
  media_lock = xSemaphoreCreateMutex();
  screen_task = xTaskGetCurrentTaskHandle();
  face_init();
  const gpio_config_t mode_button = {
      .pin_bit_mask = (1ULL << MODE_BUTTON_GPIO) | (1ULL << GPIO_NUM_0),
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_ENABLE};
  ESP_ERROR_CHECK(gpio_config(&mode_button));
  assistant_start(gpio_get_level(MODE_BUTTON_GPIO) == 0);
  BaseType_t button_started =
      xTaskCreate(mode_button_task, "mode_button", 2048, NULL, 3, NULL);
  ESP_ERROR_CHECK(button_started == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
  ESP_LOGI("player", "GPIO13 mode button: active low");
  done = xSemaphoreCreateBinary();
  gpio_config_t backlight = {.pin_bit_mask = 1ULL << 17,
                             .mode = GPIO_MODE_OUTPUT};
  ESP_ERROR_CHECK(gpio_config(&backlight));
  gpio_set_level(17, 0);
  spi_bus_config_t bus = {.sclk_io_num = 12,
                          .mosi_io_num = 11,
                          .miso_io_num = -1,
                          .quadwp_io_num = -1,
                          .quadhd_io_num = -1,
                          .max_transfer_sz = 240 * 20 * 2};
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
  esp_lcd_panel_io_handle_t io;
  esp_lcd_panel_io_spi_config_t cfg = {.dc_gpio_num = 9,
                                       .cs_gpio_num = 10,
                                       .pclk_hz = 20000000,
                                       .lcd_cmd_bits = 8,
                                       .lcd_param_bits = 8,
                                       .spi_mode = 0,
                                       .trans_queue_depth = 1,
                                       .on_color_trans_done = transferred};
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &cfg, &io));
  esp_lcd_panel_handle_t panel;
  esp_lcd_panel_dev_config_t dev = {.reset_gpio_num = 18,
                                    .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                                    .bits_per_pixel = 16};
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &dev, &panel));
  uint16_t *buf = heap_caps_malloc(240 * 20 * 2, MALLOC_CAP_DMA);
  assert(buf);
  uint16_t colors565[256];
  for (unsigned p = 0; p < 256; ++p) {
    unsigned r = (p >> 5) * 31 / 7, g = ((p >> 2) & 7) * 63 / 7;
    uint16_t rgb = (r << 11) | (g << 5) | ((p & 3) * 31 / 3);
    colors565[p] = (rgb >> 8) | (rgb << 8);
  }
  audio_start();
  vTaskPrioritySet(NULL, 3);
  ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
  gpio_set_level(17, 1);
  for (int c = 0; c < 3; c++) {
    uint16_t colors[] = {0x00f8, 0xe007, 0x1f00};
    for (int i = 0; i < 240 * 20; i++)
      buf[i] = colors[c];
    for (int y = 0; y < 240; y += 20) {
      ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, 240, y + 20, buf));
      xSemaphoreTake(done, portMAX_DELAY);
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "animation");
  uint32_t header[4] = {0};
  if (part)
    ESP_ERROR_CHECK(esp_partition_read(part, 0, header, sizeof(header)));
  if (header[0] != 0x314d4e41 || header[1] != 240 || header[2] != 240 ||
      header[3] == 0 || header[3] > 250) {
    ESP_LOGI("player", "No onboard animation; SD and camera remain available");
    header[3] = 0;
  }
  uint8_t *pixels = malloc(240 * 20);
  assert(pixels);
  ESP_LOGI("player", "Playing %lu frames, SCLK12 MOSI11 CS10 DC9 RST18 BL17",
           (unsigned long)header[3]);
  size_t flash_pos = 16;
  uint32_t flash_frame = 0;
  bool show_camera = false;
  bool manual_mode = false;
  unsigned handled_presses = 0;
  int64_t camera_frame_time = 0;
  uint32_t camera_seq=0;
  unsigned displayed = 0;
  int64_t media_started = 0;
  int64_t display_report = esp_timer_get_time();
  uint8_t *camera_image=heap_caps_calloc(1,57600,MALLOC_CAP_SPIRAM);
  assert(camera_image);
  for (;;) {
    xSemaphoreTake(media_lock, portMAX_DELAY);
    bool next_camera = manual_mode ? show_camera : media_count == 0;
    unsigned presses = atomic_load(&button_presses);
    if (presses != handled_presses) {
      if ((presses - handled_presses) % 2 != 0)
        next_camera = !next_camera;
      handled_presses = presses;
      manual_mode = true;
      ESP_LOGI("player", "GPIO13 selected %s",
               next_camera ? "CAMERA" : "ANIMATION");
    }
    if (show_camera != next_camera) {
      show_camera = next_camera;
      camera_mode(show_camera);
      camera_frame_time = 0;
      displayed = 0;
      display_report = esp_timer_get_time();
    }
    uint32_t face_ms;
    int64_t face_started=esp_timer_get_time();
    FILE *face_asset=face_frame(manual_mode && show_camera,&face_ms);
    if(face_asset) {
      for(int y=0;y<240;y+=20) {
        if(fread(pixels,1,4800,face_asset)!=4800) {face_read_error();break;}
        for(int i=0;i<4800;++i) buf[i]=colors565[pixels[i]];
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel,0,y,240,y+20,buf));
        xSemaphoreTake(done,portMAX_DELAY);
      }
      xSemaphoreGive(media_lock);
      if(face_ms<10) face_ms=10;
      if(face_ms>60000) face_ms=60000;
      int64_t remaining=(int64_t)face_ms*1000-(esp_timer_get_time()-face_started);
      if(remaining>1000) ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(remaining/1000));
      else vTaskDelay(1);
      continue;
    }
    if (show_camera) {
      if(camera_copy(camera_image,&camera_seq)) {
        if (!camera_frame_time)
          ESP_LOGI("player", "USB camera frame on screen");
        camera_frame_time = esp_timer_get_time();
        for(int y=0;y<240;y+=20){
          const uint8_t *source = camera_image + y * 240;
          for (int i = 0; i < 4800; ++i) buf[i] = colors565[source[i]];
          ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel,0,y,240,y+20,buf));xSemaphoreTake(done,portMAX_DELAY);
        }
        ++displayed;
        int64_t elapsed = esp_timer_get_time() - display_report;
        if (elapsed >= 5000000) {
          ESP_LOGI("player", "Camera displayed %.1f FPS", displayed * 1000000.0 / elapsed);
          displayed = 0;
          display_report += elapsed;
        }
      }
      if (camera_frame_time && esp_timer_get_time() - camera_frame_time < 2000000) {
        xSemaphoreGive(media_lock);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
        continue;
      }
    }
    if (media_file && frame_index >= media_header[3]) {
      if (frame_index > 1 && media_started) {
        int64_t duration = esp_timer_get_time() - media_started;
        ESP_LOGI("player", "SD animation displayed %.1f FPS (%lu frames)",
                 frame_index * 1000000.0 / duration, (unsigned long)frame_index);
      }
      close_media();
      media_index = (media_index + 1) % media_count;
    }
    if (media_count && !media_file) {
      media_file = fopen(media[media_index], "rb");
      if (media_file) {
        struct stat st;
        bool valid = fread(media_header, 1, 16, media_file) == 16 &&
                     media_header[0] == 0x314d4e41 && media_header[1] == 240 &&
                     media_header[2] == 240 && media_header[3] > 0;
        valid =
            valid && !stat(media[media_index], &st) &&
            (uint64_t)st.st_size == 16ULL + (uint64_t)media_header[3] * 57604;
        if (!valid) {
          ESP_LOGE("player", "Invalid visual %s", media[media_index]);
          close_media();
          media_index = (media_index + 1) % media_count;
        } else {
          media_started = esp_timer_get_time();
          ESP_LOGI("player", "SD PLAY %s", media[media_index]);
        }
      } else
        media_index = (media_index + 1) % media_count;
    }
    uint32_t ms = 100;
    bool from_sd = media_file != NULL, ok = true;
    if (!from_sd && !header[3]) {
      xSemaphoreGive(media_lock);
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40));
      continue;
    }
    int64_t start = esp_timer_get_time();
    if (from_sd) {
      ok = fread(&ms, 1, 4, media_file) == 4;
    } else {
      if (flash_frame >= header[3]) {
        flash_pos = 16;
        flash_frame = 0;
        ESP_LOGI("player", "Animation loop complete");
      }
      ESP_ERROR_CHECK(esp_partition_read(part, flash_pos, &ms, 4));
      flash_pos += 4;
    }
    for (int y = 0; ok && y < 240; y += 20) {
      if (from_sd)
        ok = fread(pixels, 1, 4800, media_file) == 4800;
      else {
        ESP_ERROR_CHECK(esp_partition_read(part, flash_pos, pixels, 4800));
        flash_pos += 4800;
      }
      if (!ok)
        break;
      for (int i = 0; i < 4800; ++i) buf[i] = colors565[pixels[i]];
      ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, 240, y + 20, buf));
      xSemaphoreTake(done, portMAX_DELAY);
    }
    if (from_sd) {
      if (ok)
        frame_index++;
      else {
        close_media();
        media_index = (media_index + 1) % media_count;
      }
    } else
      flash_frame++;
    xSemaphoreGive(media_lock);
    if (ms < 10)
      ms = 10;
    if (ms > 60000)
      ms = 60000;
    int64_t remaining = (int64_t)ms * 1000 - (esp_timer_get_time() - start);
    if (remaining > 1000)
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(remaining / 1000));
    else
      vTaskDelay(1);
  }
}
