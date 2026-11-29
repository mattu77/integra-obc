# The RotationsOrder plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(RotationsOrder
    ID          org.integra.obc.rotationsorder
    VERSION     1.0.0
    DESCRIPTION "Rotations Order (sets the container rotation order)"
    CLASSES     CONTAINER_FUNCTION:RotationsOrder
    SOURCES     RotationsOrder.cpp RotationsOrderParams.h
    ICONS       icons/RotationsOrder.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
