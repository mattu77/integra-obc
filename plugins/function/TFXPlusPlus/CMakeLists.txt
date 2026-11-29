# The TFXPlusPlus plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFXPlusPlus
    ID          org.integra.obc.tfxplusplus
    VERSION     1.0.0
    DESCRIPTION "TFX++ text effect (per-character curves)"
    CLASSES     CONTAINER_FUNCTION:TFXPlusPlus
    SOURCES     TFXPlusPlus.cpp TFXPlusPlusParams.h
    ICONS       icons/TFXPlusPlus.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
