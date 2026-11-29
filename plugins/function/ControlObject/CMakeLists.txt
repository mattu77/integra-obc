# The ControlObject plugin module (PCT).
obc_add_plugin(ControlObject
    ID          org.integra.obc.controlobject
    VERSION     1.0.0
    DESCRIPTION "ControlObject (the template field table and its command interface)"
    CLASSES     CONTAINER_FUNCTION:ControlObject
    SOURCES     ControlObject.cpp ControlObjectParams.h
    ICONS       icons/ControlObject.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
