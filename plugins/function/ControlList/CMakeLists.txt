# The ControlList plugin module (PC2).
obc_add_plugin(ControlList
    ID          org.integra.obc.controllist
    VERSION     1.0.0
    DESCRIPTION "ControlList (a template table of rows)"
    CLASSES     CONTAINER_FUNCTION:ControlList
    SOURCES     ControlList.cpp ControlListParams.h
    ICONS       icons/ControlList.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
