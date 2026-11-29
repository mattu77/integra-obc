# The DataTime plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataTime
    ID          org.integra.obc.datatime
    VERSION     1.0.0
    DESCRIPTION "DataTime (a time value broken down into data fields)"
    CLASSES     CONTAINER_FUNCTION:DataTime
    SOURCES     DataTime.cpp DataTimeParams.h
    ICONS       icons/DataTime.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 2" "ANIM 2")
