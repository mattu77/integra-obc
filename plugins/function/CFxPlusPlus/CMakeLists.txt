# The CFxPlusPlus plugin module (specs/plugins/b4c.md PB4C§9).
obc_add_plugin(CFxPlusPlus
    ID          org.integra.obc.cfxplusplus
    VERSION     1.0.0
    DESCRIPTION "CFX++ container effect (children along a PathFinder curve)"
    CLASSES     CONTAINER_FUNCTION:CFxPlusPlus
    SOURCES     CFxPlusPlus.cpp CFxPlusPlusParams.h
    ICONS       icons/CFxPlusPlus.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 3")
