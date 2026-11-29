# The TFxExplode plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxExplode
    ID          org.integra.obc.tfxexplode
    VERSION     1.0.0
    DESCRIPTION "TFX Explode text effect (characters fly apart)"
    CLASSES     CONTAINER_FUNCTION:TFxExplode
    SOURCES     TFxExplode.cpp TFxExplodeParams.h
    ICONS       icons/TFxExplode.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
