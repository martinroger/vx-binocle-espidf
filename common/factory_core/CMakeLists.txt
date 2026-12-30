# Web and maintenance part of the factory apps: Wi-Fi access point, web server, live WebSocket, firmware update,
# partitions and NVS pages. No CONFIG_* of any app: everything comes in through FactoryConfig.
# json_text.hpp is plain C++ (host-tested in common/test). ".." gives access to the shared header nvs_settings.hpp.
idf_component_register(SRCS "src/factory_server.cpp" "src/nvs_routes.cpp" "src/partition_routes.cpp" "src/upload_route.cpp"
                    INCLUDE_DIRS "include"
                    PRIV_INCLUDE_DIRS "src" ".."
                    REQUIRES esp_http_server
                    PRIV_REQUIRES nvs_flash esp_netif esp_event esp_wifi mdns app_update esp_partition spiffs esp_app_format)

# httpd_uri_t is filled by field name, the fields left out are zero
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
