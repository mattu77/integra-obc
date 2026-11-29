# The ControlParameter plugin module (PCT).
obc_add_plugin(ControlParameter
    ID          org.integra.obc.controlparameter
    VERSION     1.0.0
    DESCRIPTION "ControlParameter (a template field for a property)"
    CLASSES     CONTAINER_FUNCTION:ControlParameter
    SOURCES     ControlParameter.cpp ControlParameterParams.h
    ICONS       icons/ControlParameter.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
