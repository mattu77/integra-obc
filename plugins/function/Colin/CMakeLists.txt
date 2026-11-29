# The Colin plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Colin
    ID          org.integra.obc.colin
    VERSION     1.0.0
    DESCRIPTION "Colin (lines a container up between two containers)"
    CLASSES     CONTAINER_FUNCTION:Colin
    SOURCES     Colin.cpp ColinParams.h
    ICONS       icons/Colin.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
