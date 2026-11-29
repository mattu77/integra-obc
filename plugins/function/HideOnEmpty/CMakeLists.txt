# The HideOnEmpty plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(HideOnEmpty
    ID          org.integra.obc.hideonempty
    VERSION     1.0.0
    DESCRIPTION "Hide-On-Empty function (hides its container when a text is empty)"
    CLASSES     CONTAINER_FUNCTION:HideOnEmpty
    SOURCES     HideOnEmpty.cpp HideOnEmptyParams.h
    ICONS       icons/HideOnEmpty.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
