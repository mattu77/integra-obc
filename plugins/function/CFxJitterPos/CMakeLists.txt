# The CFxJitterPos plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxJitterPos
    ID          org.integra.obc.cfxjitterpos
    VERSION     1.0.0
    DESCRIPTION "CFX Jitter Position container effect"
    CLASSES     CONTAINER_FUNCTION:CFxJitterPos
    SOURCES     CFxJitterPos.cpp CFxJitterPosParams.h
    ICONS       icons/CFxJitterPos.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
