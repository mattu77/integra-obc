# The TFxSize plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxSize
    ID          org.integra.obc.tfxsize
    VERSION     1.0.0
    DESCRIPTION "TFX Size text effect (per-character size factor)"
    CLASSES     CONTAINER_FUNCTION:TFxSize
    SOURCES     TFxSize.cpp TFxSizeParams.h
    ICONS       icons/TFxSize.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
