# The DataAction plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(DataAction
    ID          org.integra.obc.dataaction
    VERSION     1.0.0
    DESCRIPTION "DataAction (runs an action on every assignment of a data field)"
    CLASSES     CONTAINER_FUNCTION:DataAction
    SOURCES     DataAction.cpp DataActionParams.h
    ICONS       icons/DataAction.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
