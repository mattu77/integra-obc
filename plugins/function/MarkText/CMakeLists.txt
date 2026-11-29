# The MarkText plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(MarkText
    ID          org.integra.obc.marktext
    VERSION     1.0.0
    DESCRIPTION "Mark Text (highlights the matches of a text or a regular expression)"
    CLASSES     CONTAINER_FUNCTION:MarkText
    SOURCES     MarkText.cpp MarkTextParams.h
    ICONS       icons/MarkText.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "TEXT 2")
