# The ControlNum plugin module (PC2).
obc_add_plugin(ControlNum
    ID          org.integra.obc.controlnum
    VERSION     1.0.0
    DESCRIPTION "ControlNum (a template field for a formatted number)"
    CLASSES     CONTAINER_FUNCTION:ControlNum
    SOURCES     ControlNum.cpp ControlNumParams.h
    ICONS       icons/ControlNum.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
