# The CFxExplode plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFxExplode
    ID          org.integra.obc.cfxexplode
    VERSION     1.0.0
    DESCRIPTION "CFX Explode container effect (children thrown apart)"
    CLASSES     CONTAINER_FUNCTION:CFxExplode
    SOURCES     CFxExplode.cpp CFxExplodeParams.h
    ICONS       icons/CFxExplode.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
