# The TimeDisplace plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(TimeDisplace
    ID          org.integra.obc.timedisplace
    VERSION     1.0.0
    DESCRIPTION "Time Displacement (animation time offsets from an image)"
    CLASSES     CONTAINER_FUNCTION:TimeDisplace
    SOURCES     TimeDisplace.cpp TimeDisplaceParams.h
    ICONS       icons/TimeDisplace.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4" "ASST 1")
