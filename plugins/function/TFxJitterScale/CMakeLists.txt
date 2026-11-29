# The TFxJitterScale plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxJitterScale
    ID          org.integra.obc.tfxjitterscale
    VERSION     1.0.0
    DESCRIPTION "TFX Jitter Scale text effect (random per-character scale)"
    CLASSES     CONTAINER_FUNCTION:TFxJitterScale
    SOURCES     TFxJitterScale.cpp TFxJitterScaleParams.h
    ICONS       icons/TFxJitterScale.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
