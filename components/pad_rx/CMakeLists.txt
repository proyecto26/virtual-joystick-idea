# Multi-slot receiver for Virtual Joystick packets. Firmware builds the ESP-NOW
# backend and the platform-free core; the packet decoder comes from app_pad.
# The Host simulator compiles pad_rx_host.c, pad_rx_core.c and
# ../app_pad/pad_packet.c instead, through game.sim.json.
#
# The Virtual Joystick controller itself never calls the receiver: it is built
# here so every firmware build compiles the ESP-NOW backend, and the linker
# drops it because nothing references it.
idf_component_register(SRCS "pad_rx_espnow.c" "pad_rx_core.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    PRIV_REQUIRES app_pad esp_wifi esp_netif esp_event nvs_flash esp_timer freertos heap log)
