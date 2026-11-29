# The TFxJitterAlpha plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxJitterAlpha
    ID          org.integra.obc.tfxjitteralpha
    VERSION     1.0.0
    DESCRIPTION "TFX Jitter Alpha text effect (random per-character alpha)"
    CLASSES     CONTAINER_FUNCTION:TFxJitterAlpha
    SOURCES     TFxJitterAlpha.cpp TFxJitterAlphaParams.h
    ICONS       icons/TFxJitterAlpha.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
