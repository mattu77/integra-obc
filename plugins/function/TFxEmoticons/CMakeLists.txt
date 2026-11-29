# The TFxEmoticons plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TFxEmoticons
    ID          org.integra.obc.tfxemoticons
    VERSION     1.0.0
    DESCRIPTION "TFX Emote (containers drawn in place of text tokens)"
    CLASSES     CONTAINER_FUNCTION:TFxEmoticons
    SOURCES     TFxEmoticons.cpp TFxEmoticonsParams.h
    ICONS       icons/TFxEmoticons.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
