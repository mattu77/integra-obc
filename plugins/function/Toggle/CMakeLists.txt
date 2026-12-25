# The Toggle plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(Toggle
    ID          org.integra.obc.toggle
    VERSION     1.1.0
    DESCRIPTION "Toggle (Transition Logic layer object)"
    CLASSES     CONTAINER_FUNCTION:Toggle
    SOURCES     Toggle.cpp ToggleParams.h
    ICONS       icons/Toggle.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
