# The TFxAlpha plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxAlpha
    ID          org.integra.obc.tfxalpha
    VERSION     1.0.0
    DESCRIPTION "TFX Alpha text effect (per-character alpha)"
    CLASSES     CONTAINER_FUNCTION:TFxAlpha
    SOURCES     TFxAlpha.cpp TFxAlphaParams.h
    ICONS       icons/TFxAlpha.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
