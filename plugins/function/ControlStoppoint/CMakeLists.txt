# The ControlStoppoint plugin module (PC3).
obc_add_plugin(ControlStoppoint
    ID          org.integra.obc.controlstoppoint
    VERSION     1.0.0
    DESCRIPTION "ControlStoppoint (a template field for a director stop time)"
    CLASSES     CONTAINER_FUNCTION:ControlStoppoint
    SOURCES     ControlStoppoint.cpp ControlStoppointParams.h
    ICONS       icons/ControlStoppoint.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
