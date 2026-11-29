# The TFxRotate plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxRotate
    ID          org.integra.obc.tfxrotate
    VERSION     1.0.0
    DESCRIPTION "TFX Rotate text effect (per-character rotation)"
    CLASSES     CONTAINER_FUNCTION:TFxRotate
    SOURCES     TFxRotate.cpp TFxRotateParams.h
    ICONS       icons/TFxRotate.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
