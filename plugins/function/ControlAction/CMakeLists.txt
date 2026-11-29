# The ControlAction plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlAction
    ID          org.integra.obc.controlaction
    VERSION     1.0.0
    DESCRIPTION "ControlAction (a template field that runs an action)"
    CLASSES     CONTAINER_FUNCTION:ControlAction
    SOURCES     ControlAction.cpp ControlActionParams.h ControlActionRun.h
    ICONS       icons/ControlAction.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
