# The ControlPie (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(ControlPie
    ID          org.integra.obc.controlpie
    VERSION     1.0.0
    DESCRIPTION "ControlPie (template fields for the pie slice values)"
    CLASSES     CONTAINER_FUNCTION:ControlPie
    SOURCES     ControlPie.cpp ControlPieParams.h
    ICONS       icons/ControlPie.svg
    REQUIRES    "CORE 1" "PARM 1")
