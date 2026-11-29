# The CFxJitterScale plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxJitterScale
    ID          org.integra.obc.cfxjitterscale
    VERSION     1.0.0
    DESCRIPTION "CFX Jitter Scale container effect"
    CLASSES     CONTAINER_FUNCTION:CFxJitterScale
    SOURCES     CFxJitterScale.cpp CFxJitterScaleParams.h
    ICONS       icons/CFxJitterScale.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
