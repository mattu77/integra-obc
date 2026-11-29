# The CFxJitterColor plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxJitterColor
    ID          org.integra.obc.cfxjittercolor
    VERSION     1.0.0
    DESCRIPTION "CFX Jitter Color container effect"
    CLASSES     CONTAINER_FUNCTION:CFxJitterColor
    SOURCES     CFxJitterColor.cpp CFxJitterColorParams.h
    ICONS       icons/CFxJitterColor.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
