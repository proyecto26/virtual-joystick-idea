# Firmware builds the ESP-NOW link; the Host simulator compiles pad_link_host.c
# instead, through game.sim.json.
idf_component_register(SRCS "pad_link_espnow.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash freertos heap log)
