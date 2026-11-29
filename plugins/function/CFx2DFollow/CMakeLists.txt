# The CFx2DFollow plugin module (specs/plugins/b4c.md PB4C).
obc_add_plugin(CFx2DFollow
    ID          org.integra.obc.cfx2dfollow
    VERSION     1.0.0
    DESCRIPTION "CFX 2D Follow container effect (children along a 2DRibbon)"
    CLASSES     CONTAINER_FUNCTION:CFx2DFollow
    SOURCES     CFx2DFollow.cpp CFx2DFollowParams.h
    ICONS       icons/CFx2DFollow.svg
    LINK        obc_containerfx obc_ribbon
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
