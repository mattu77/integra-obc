# The CFxRotate plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxRotate
    ID          org.integra.obc.cfxrotate
    VERSION     1.0.0
    DESCRIPTION "CFX Rotate container effect (per-child rotation at draw time)"
    CLASSES     CONTAINER_FUNCTION:CFxRotate
    SOURCES     CFxRotate.cpp CFxRotateParams.h
    ICONS       icons/CFxRotate.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
