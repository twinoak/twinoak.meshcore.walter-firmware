# platform/ - the ESP-IDF implementations of interfaces/ (the architecture's hal/): thin, no
# logic, "kept so thin that reading it is the test" (docs/ARCHITECTURE.md §1). Task p0-03: the
# pins on the GPIO driver, the clock, retained storage in RTC memory, the boot reason, the USB
# console's bytes. Task p1-02: the UART to the radio (uart.cpp). Task p2-02: the `rakfw`
# partition behind interfaces::FlashRegion (flash_partition.cpp). Task p2-04: the two application
# slots and ESP-IDF's rollback behind interfaces::OwnUpdate (own_update.cpp, app_update).
# Task p3-03: the settings in NVS behind interfaces::KeyValue (key_value.cpp). Task p3-04: deep
# sleep, its two wake sources and whether a USB host is there (sleeper.cpp). Task p16-05: the
# module's PSRAM behind the external half of interfaces::Scratch (heap.cpp, esp_psram).
# Task p24-02: the second task, which asks once a second whether the wake has to be ended from
# outside its own (wake_watch_task.cpp; the asking itself is core/cycle/wake_watch.h).
# Task p24-04: the chip's own watchdog, the RTC watchdog through ESP-IDF's wdt_hal (chip_watchdog.cpp;
# the rule is core/cycle/wake_guard.h and what ESP-IDF does with it is core/cycle/chip_watchdog.h).
idf_component_register(
  SRCS "pins.cpp" "clock.cpp" "retained.cpp" "boot.cpp" "usb_console.cpp" "uart.cpp"
       "flash_partition.cpp" "own_update.cpp" "key_value.cpp" "sleeper.cpp"
       "entropy.cpp" "heap.cpp" "wake_watch_task.cpp" "chip_watchdog.cpp"
  INCLUDE_DIRS "include"
  REQUIRES interfaces core esp_driver_gpio esp_driver_uart esp_timer
           esp_driver_usb_serial_jtag vfs esp_system esp_hw_support esp_rom soc
           esp_partition app_update esp_app_format nvs_flash esp_psram hal)

include(${CMAKE_CURRENT_LIST_DIR}/../../tools/cmake/ours.cmake)
twinoak_ours(${COMPONENT_LIB})
