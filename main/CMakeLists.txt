idf_component_register(SRCS "main.c" "cmd_phy.c" "cmd_fm.c" "cmd_ntsc.c" "ntsc_tx.S" "cmd_scene.c" "tile_tx.S"
                       PRIV_REQUIRES bt
                       INCLUDE_DIRS ".")

# sc_frame() runs in the gap at the end of each frame, too short at the default -Og
set_source_files_properties(cmd_scene.c PROPERTIES COMPILE_OPTIONS "-O2")
