# The 2DFollow plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(2DFollow
    ID          org.integra.obc.2dfollow
    VERSION     1.0.0
    DESCRIPTION "2D Follow function (places its container on a 2D Ribbon)"
    CLASSES     CONTAINER_FUNCTION:2DFollow
    SOURCES     2DFollow.cpp 2DFollowParams.h
    ICONS       icons/2DFollow.svg
    LINK        obc_layout obc_ribbon
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
