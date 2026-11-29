# The ControlDataAction plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlDataAction
    ID          org.integra.obc.controldataaction
    VERSION     1.0.0
    DESCRIPTION "ControlDataAction (a template field that re-binds the container's DataAction)"
    CLASSES     CONTAINER_FUNCTION:ControlDataAction
    SOURCES     ControlDataAction.cpp ControlDataActionParams.h
    ICONS       icons/ControlDataAction.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
