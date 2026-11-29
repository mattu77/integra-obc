# The CFxJitterAlpha plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxJitterAlpha
    ID          org.integra.obc.cfxjitteralpha
    VERSION     1.0.0
    DESCRIPTION "CFX Jitter Alpha container effect"
    CLASSES     CONTAINER_FUNCTION:CFxJitterAlpha
    SOURCES     CFxJitterAlpha.cpp CFxJitterAlphaParams.h
    ICONS       icons/CFxJitterAlpha.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
