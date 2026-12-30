idf_component_register(SRCS "main.cpp" "can_monitor.cpp" "inputs_web.cpp"
                    INCLUDE_DIRS "."
                    REQUIRES factory_core micro_ext twai_daemon esp_driver_twai esp_http_server json)

# httpd_uri_t is filled by field name, the fields left out are zero
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)

factory_core_create_web_image(web)
