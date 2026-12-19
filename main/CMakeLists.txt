idf_component_register(SRCS "main.c" "cmd_scene.c" "tile_tx.S"
                       PRIV_REQUIRES console esp_phy esp_wifi nvs_flash esp_driver_usb_serial_jtag esp_driver_tsens esp_driver_gpio esp_timer
                       INCLUDE_DIRS ".")

# sc_frame() runs in the gap at the end of each frame, too short at the default -Og
set_source_files_properties(cmd_scene.c PROPERTIES COMPILE_OPTIONS "-O2")
