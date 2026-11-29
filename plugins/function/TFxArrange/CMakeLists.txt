# The TFxArrange plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxArrange
    ID          org.integra.obc.tfxarrange
    VERSION     1.0.0
    DESCRIPTION "TFX Arrange text effect (characters on a circle or wave)"
    CLASSES     CONTAINER_FUNCTION:TFxArrange
    SOURCES     TFxArrange.cpp TFxArrangeParams.h
    ICONS       icons/TFxArrange.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
