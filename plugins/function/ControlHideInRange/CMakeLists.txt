# The ControlHideInRange plugin module (PC3).
obc_add_plugin(ControlHideInRange
    ID          org.integra.obc.controlhideinrange
    VERSION     1.0.0
    DESCRIPTION "ControlHideInRange (shows or hides its container by an input range)"
    CLASSES     CONTAINER_FUNCTION:ControlHideInRange
    SOURCES     ControlHideInRange.cpp ControlHideInRangeParams.h ControlNumber.h
    ICONS       icons/ControlHideInRange.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
