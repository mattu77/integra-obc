# The ControlScaling plugin module (PC3).
obc_add_plugin(ControlScaling
    ID          org.integra.obc.controlscaling
    VERSION     1.0.0
    DESCRIPTION "ControlScaling (a template field for a normalised scaling)"
    CLASSES     CONTAINER_FUNCTION:ControlScaling
    SOURCES     ControlScaling.cpp ControlScalingParams.h
    ICONS       icons/ControlScaling.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
