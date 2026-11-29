# The ControlActionTable plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlActionTable
    ID          org.integra.obc.controlactiontable
    VERSION     1.0.0
    DESCRIPTION "ControlActionTable (a template field that runs the actions of the matching rows)"
    CLASSES     CONTAINER_FUNCTION:ControlActionTable
    SOURCES     ControlActionTable.cpp ControlActionTableParams.h
    ICONS       icons/ControlActionTable.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
