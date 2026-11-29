# The AnalogWatch plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(AnalogWatch
    ID          org.integra.obc.analogwatch
    VERSION     1.0.0
    DESCRIPTION "Analog watch hand (the container rotation follows the local time)"
    CLASSES     CONTAINER_FUNCTION:AnalogWatch
    SOURCES     AnalogWatch.cpp AnalogWatchParams.h
    ICONS       icons/AnalogWatch.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "ANIM 2")
