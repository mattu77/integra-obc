# The ClockRotation plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(ClockRotation
    ID          org.integra.obc.clockrotation
    VERSION     1.0.0
    DESCRIPTION "24 H.M.S. clock rotation (seconds / minutes / hours on one axis)"
    CLASSES     CONTAINER_FUNCTION:ClockRotation
    SOURCES     ClockRotation.cpp ClockRotationParams.h
    ICONS       icons/ClockRotation.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "ANIM 2")
