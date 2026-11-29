# The CFxScale plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxScale
    ID          org.integra.obc.cfxscale
    VERSION     1.0.0
    DESCRIPTION "CFX Scale container effect (per-child scale at draw time)"
    CLASSES     CONTAINER_FUNCTION:CFxScale
    SOURCES     CFxScale.cpp CFxScaleParams.h
    ICONS       icons/CFxScale.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
