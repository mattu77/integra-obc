# The Autofollow plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Autofollow
    ID          org.integra.obc.autofollow
    VERSION     1.0.0
    DESCRIPTION "Auto Follow function (places its container next to a reference)"
    CLASSES     CONTAINER_FUNCTION:Autofollow
    SOURCES     Autofollow.cpp AutofollowParams.h
    ICONS       icons/Autofollow.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
