# The DataCondition plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataCondition
    ID          org.integra.obc.datacondition
    VERSION     1.0.0
    DESCRIPTION "DataCondition (an action when a data field meets a condition)"
    CLASSES     CONTAINER_FUNCTION:DataCondition
    SOURCES     DataCondition.cpp DataConditionParams.h
    ICONS       icons/DataCondition.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
