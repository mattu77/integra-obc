# The TFxSlide plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxSlide
    ID          org.integra.obc.tfxslide
    VERSION     1.0.0
    DESCRIPTION "TFX Slide text effect (per-character offset)"
    CLASSES     CONTAINER_FUNCTION:TFxSlide
    SOURCES     TFxSlide.cpp TFxSlideParams.h
    ICONS       icons/TFxSlide.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
