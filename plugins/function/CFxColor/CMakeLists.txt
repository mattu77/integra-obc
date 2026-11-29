# The CFxColor plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxColor
    ID          org.integra.obc.cfxcolor
    VERSION     1.0.0
    DESCRIPTION "CFX Color container effect (per-child colour at draw time)"
    CLASSES     CONTAINER_FUNCTION:CFxColor
    SOURCES     CFxColor.cpp CFxColorParams.h
    ICONS       icons/CFxColor.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
