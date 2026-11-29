# The ControlOmo plugin module (PC3).
obc_add_plugin(ControlOmo
    ID          org.integra.obc.controlomo
    VERSION     1.0.0
    DESCRIPTION "ControlOmo (a template field for the Omo of its container)"
    CLASSES     CONTAINER_FUNCTION:ControlOmo
    SOURCES     ControlOmo.cpp ControlOmoParams.h
    ICONS       icons/ControlOmo.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
