# Sensor drivers shared by the boards. No pins, no globals and no CONFIG_* of any app: everything comes in through
# each class's configuration struct. pulse_meter.hpp and resistive_sender.hpp are plain C++ (host-tested in common/test).
idf_component_register(SRCS "src/input_expander.cpp" "src/pulse_capture.cpp"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_driver_gpio esp_driver_mcpwm esp_driver_gptimer esp_timer pca9557 tca95x5 i2cdev)
