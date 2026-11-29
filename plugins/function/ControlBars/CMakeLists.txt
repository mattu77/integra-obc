# The ControlBars (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(ControlBars
    ID          org.integra.obc.controlbars
    VERSION     1.0.0
    DESCRIPTION "ControlBars (template fields for the bar values)"
    CLASSES     CONTAINER_FUNCTION:ControlBars
    SOURCES     ControlBars.cpp ControlBarsParams.h
    ICONS       icons/ControlBars.svg
    REQUIRES    "CORE 1" "PARM 1")
