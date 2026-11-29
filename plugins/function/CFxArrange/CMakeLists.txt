# The CFxArrange plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxArrange
    ID          org.integra.obc.cfxarrange
    VERSION     1.0.0
    DESCRIPTION "CFX Arrange container effect (children on a circle or wave)"
    CLASSES     CONTAINER_FUNCTION:CFxArrange
    SOURCES     CFxArrange.cpp CFxArrangeParams.h
    ICONS       icons/CFxArrange.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
