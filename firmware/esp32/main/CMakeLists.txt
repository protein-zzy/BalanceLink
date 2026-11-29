idf_component_register(SRCS "player.c" "audio.c" "camera.c" "assistant.c" REQUIRES esp_wifi esp_event esp_netif esp_http_client esp_http_server nvs_flash esp_lcd esp_driver_spi esp_driver_gpio esp_driver_i2s esp_driver_rmt esp_driver_sdmmc sdmmc esp_partition esp_timer usb usb_host_uvc fatfs)

set_source_files_properties(camera.c player.c PROPERTIES COMPILE_OPTIONS "-O3")
target_sources(${COMPONENT_LIB} PRIVATE "sd_export.c" "expressions.c")
idf_component_get_property(uart_lib esp_driver_uart COMPONENT_LIB)
target_link_libraries(${COMPONENT_LIB} PRIVATE ${uart_lib})
if(CAR_PLAN_LOG_ONLY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CAR_PLAN_LOG_ONLY=1)
endif()
