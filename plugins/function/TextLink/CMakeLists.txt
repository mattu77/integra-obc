# The TextLink plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TextLink
    ID          org.integra.obc.textlink
    VERSION     1.0.0
    DESCRIPTION "Textlink (copies its text into linked containers)"
    CLASSES     CONTAINER_FUNCTION:TextLink
    SOURCES     TextLink.cpp TextLinkParams.h
    ICONS       icons/TextLink.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
