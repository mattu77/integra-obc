# The ControlClock plugin module (PC3).
obc_add_plugin(ControlClock
    ID          org.integra.obc.controlclock
    VERSION     1.0.0
    DESCRIPTION "ControlClock (a template field for a clock)"
    CLASSES     CONTAINER_FUNCTION:ControlClock
    SOURCES     ControlClock.cpp ControlClockParams.h
    ICONS       icons/ControlClock.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
