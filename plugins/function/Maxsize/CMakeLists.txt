# The Maxsize plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Maxsize
    ID          org.integra.obc.maxsize
    VERSION     1.0.0
    DESCRIPTION "MaxSize function (scales its container to a maximum size)"
    CLASSES     CONTAINER_FUNCTION:Maxsize
    SOURCES     Maxsize.cpp MaxsizeParams.h
    ICONS       icons/Maxsize.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
