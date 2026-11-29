# The TextParam plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TextParam
    ID          org.integra.obc.textparam
    VERSION     1.0.0
    DESCRIPTION "Text Param (tracking, leading, word spacing and drop shadow of a classic text)"
    CLASSES     CONTAINER_FUNCTION:TextParam
    SOURCES     TextParam.cpp TextParamParams.h
    ICONS       icons/TextParam.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
