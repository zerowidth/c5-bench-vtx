set(srcs "cert_test.c"
         "cmd_phy.c"
         "cmd_fm.c"
         "cmd_ntsc.c"
         "ntsc_tx.S"
         "cmd_scene.c"
         "tile_tx.S")
if(CONFIG_COMMANDS_ENABLE_BLE_DTM_TEST)
list(APPEND srcs "cmd_ble_dtm.c")
endif()

idf_component_register(SRCS "${srcs}"
                    PRIV_REQUIRES bt
                    INCLUDE_DIRS ".")

# sc_frame() runs in the gap at the end of each frame, too short at the default -Og
set_source_files_properties(cmd_scene.c PROPERTIES COMPILE_OPTIONS "-O2")
