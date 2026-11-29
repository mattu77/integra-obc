# The TFxScale plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxScale
    ID          org.integra.obc.tfxscale
    VERSION     1.0.0
    DESCRIPTION "TFX Scale text effect (per-character scale)"
    CLASSES     CONTAINER_FUNCTION:TFxScale
    SOURCES     TFxScale.cpp TFxScaleParams.h
    ICONS       icons/TFxScale.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
