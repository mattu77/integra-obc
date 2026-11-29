# The TFxColor plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxColor
    ID          org.integra.obc.tfxcolor
    VERSION     1.0.0
    DESCRIPTION "TFX Color text effect (per-character colour)"
    CLASSES     CONTAINER_FUNCTION:TFxColor
    SOURCES     TFxColor.cpp TFxColorParams.h
    ICONS       icons/TFxColor.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
