#include "driver/uart.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static bool send_bytes(const void *data, size_t size) {
  return uart_write_bytes(UART_NUM_0, data, size) == (int)size;
}

static bool send_text(const char *text) {
  return send_bytes(text, strlen(text));
}

static bool send_entry(char type, const char *path, long size) {
  char header[64];
  snprintf(header, sizeof(header), "%c %ld %u\n", type, size,
           (unsigned)strlen(path));
  return send_text(header) && send_text(path);
}

static bool export_file(const char *path, long remaining) {
  bool ok;
  FILE *file = fopen(path, "rb");
  if (!file) {
    ok = send_entry('E', path + 4, errno);
  } else {
    static unsigned char buffer[4096];
    uint32_t crc = 0;
    ok = remaining >= 0 && send_entry('F', path + 4, remaining);
    while (ok && remaining) {
      size_t wanted = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
      size_t actual = fread(buffer, 1, wanted, file);
      ok = actual == wanted && send_bytes(buffer, actual);
      crc = esp_rom_crc32_le(crc, buffer, actual);
      remaining -= actual;
    }
    fclose(file);
    char trailer[16];
    snprintf(trailer, sizeof(trailer), "%08lx\n", (unsigned long)crc);
    ok = ok && send_text(trailer);
  }
  return ok;
}

static bool export_tree(char *path, size_t capacity, unsigned depth, bool listing) {
  if (depth > 32)
    return false;
  DIR *directory = opendir(depth ? path : "/sd/");
  if (!directory)
    return false;
  size_t base = strlen(path);
  bool ok = true;
  struct dirent *entry;
  while (ok) {
    errno = 0;
    entry = readdir(directory);
    if (!entry) {
      ok = errno == 0;
      break;
    }
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
      continue;
    int count = snprintf(path + base, capacity - base, "/%s", entry->d_name);
    struct stat info;
    if (count < 0 || (size_t)count >= capacity - base || stat(path, &info)) {
      ok = send_entry('E', path + 4, errno);
    } else if (S_ISDIR(info.st_mode)) {
      ok = send_entry('D', path + 4, 0) &&
           (export_tree(path, capacity, depth + 1, listing) ||
            send_entry('E', path + 4, errno));
    } else if (listing) {
      ok = send_entry('L', path + 4, 0);
    } else {
      ok = export_file(path, info.st_size);
    }
    path[base] = '\0';
  }
  closedir(directory);
  return ok;
}

static void export_task(void *arg) {
  if (uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0) != ESP_OK) {
    vTaskDelete(NULL);
    return;
  }
  const char command[] = "SD_EXPORT_V1\n";
  unsigned matched = 0;
  for (;;) {
    unsigned char byte;
    if (uart_read_bytes(UART_NUM_0, &byte, 1, portMAX_DELAY) != 1)
      continue;
    matched = byte == command[matched] ? matched + 1 : (byte == command[0]);
    if (matched != sizeof(command) - 1)
      continue;
    matched = 0;
    esp_log_level_set("*", ESP_LOG_NONE);
    send_text("\nSD_EXPORT_READY\n");
    uart_wait_tx_done(UART_NUM_0, portMAX_DELAY);
    vTaskDelay(pdMS_TO_TICKS(500));
    uart_set_baudrate(UART_NUM_0, 921600);
    uart_flush_input(UART_NUM_0);
    if (uart_read_bytes(UART_NUM_0, &byte, 1, pdMS_TO_TICKS(5000)) == 1 &&
        (byte == 'G' || byte == 'L' || byte == 'P')) {
      static char path[4096];
      strcpy(path, "/sd");
      if (byte == 'P') {
        path[3] = '/';
        unsigned length = 4;
        while (length < sizeof(path) - 1 &&
               uart_read_bytes(UART_NUM_0, &byte, 1, pdMS_TO_TICKS(2000)) == 1 &&
               byte != '\n')
          path[length++] = byte;
        path[length] = 0;
        struct stat info;
        bool ok = byte == '\n' && path[4] != 0 && !strstr(path, "/../") &&
                  !stat(path, &info) && S_ISREG(info.st_mode) &&
                  export_file(path, info.st_size);
        send_text(ok ? "END\n" : "ERROR\n");
      } else
        send_text(export_tree(path, sizeof(path), 0, byte == 'L') ? "END\n" : "ERROR\n");
    }
    uart_wait_tx_done(UART_NUM_0, portMAX_DELAY);
    uart_set_baudrate(UART_NUM_0, 115200);
    esp_log_level_set("*", ESP_LOG_INFO);
  }
}

void sd_export_start(void) {
  xTaskCreate(export_task, "sd_export", 8192, NULL, 3, NULL);
}
