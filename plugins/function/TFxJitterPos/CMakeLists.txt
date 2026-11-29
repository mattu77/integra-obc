# The TFxJitterPos plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxJitterPos
    ID          org.integra.obc.tfxjitterpos
    VERSION     1.0.0
    DESCRIPTION "TFX Jitter Position text effect (random per-character offset)"
    CLASSES     CONTAINER_FUNCTION:TFxJitterPos
    SOURCES     TFxJitterPos.cpp TFxJitterPosParams.h
    ICONS       icons/TFxJitterPos.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
