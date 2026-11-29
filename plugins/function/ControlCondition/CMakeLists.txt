# The ControlCondition plugin module (PC2).
obc_add_plugin(ControlCondition
    ID          org.integra.obc.controlcondition
    VERSION     1.0.0
    DESCRIPTION "ControlCondition (a template field that runs commands on a condition)"
    CLASSES     CONTAINER_FUNCTION:ControlCondition
    SOURCES     ControlCondition.cpp ControlConditionParams.h ControlConditionRule.h
    ICONS       icons/ControlCondition.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
