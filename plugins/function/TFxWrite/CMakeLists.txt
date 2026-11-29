# The TFxWrite plugin module (specs/plugins/b4a.md PB4A§2).
obc_add_plugin(TFxWrite
    ID          org.integra.obc.tfxwrite
    VERSION     1.0.0
    DESCRIPTION "TFX Write text effect (types the text in)"
    CLASSES     CONTAINER_FUNCTION:TFxWrite
    SOURCES     TFxWrite.cpp TFxWriteParams.h
    ICONS       icons/TFxWrite.svg
    LINK        obc_textfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
