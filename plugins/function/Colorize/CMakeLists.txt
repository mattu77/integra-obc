# The Colorize plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Colorize
    ID          org.integra.obc.colorize
    VERSION     1.0.0
    DESCRIPTION "Colorize (colour groups of the children)"
    CLASSES     CONTAINER_FUNCTION:Colorize
    SOURCES     Colorize.cpp ColorizeParams.h
    ICONS       icons/Colorize.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
