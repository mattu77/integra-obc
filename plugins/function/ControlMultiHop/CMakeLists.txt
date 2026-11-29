# The ControlMultiHop plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlMultiHop
    ID          org.integra.obc.controlmultihop
    VERSION     1.0.0
    DESCRIPTION "ControlMultiHop (a template field for a HopsManager's XML)"
    CLASSES     CONTAINER_FUNCTION:ControlMultiHop
    SOURCES     ControlMultiHop.cpp ControlMultiHopParams.h
    ICONS       icons/ControlMultiHop.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
