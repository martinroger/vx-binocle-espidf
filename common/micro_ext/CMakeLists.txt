# Board layer of the micro ext board, used by its main app and its factory app. ext_inputs.hpp, ext_scan.hpp and
# ext_snapshot.hpp are plain C++ and ext_settings.hpp only needs NVS (all host-tested in common/test).
# ".." gives access to the shared header coefficients.h.
idf_component_register(SRCS "src/ads1115_adc.cpp" "src/ext_board.cpp"
                    INCLUDE_DIRS "include"
                    PRIV_INCLUDE_DIRS ".."
                    REQUIRES board_io ads111x i2cdev nvs_flash esp_driver_gpio esp_timer)
