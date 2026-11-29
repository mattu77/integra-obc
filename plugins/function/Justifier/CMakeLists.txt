# The Justifier plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Justifier
    ID          org.integra.obc.justifier
    VERSION     1.0.0
    DESCRIPTION "Justifier function (aligns its container to anchors)"
    CLASSES     CONTAINER_FUNCTION:Justifier
    SOURCES     Justifier.cpp JustifierParams.h
    ICONS       icons/Justifier.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
