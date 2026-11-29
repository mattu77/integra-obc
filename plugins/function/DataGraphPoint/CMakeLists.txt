# The DataGraphPoint (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataGraphPoint
    ID          org.integra.obc.datagraphpoint
    VERSION     1.0.0
    DESCRIPTION "DataGraphPoint (a data field to one point of a Graph)"
    CLASSES     CONTAINER_FUNCTION:DataGraphPoint
    SOURCES     DataGraphPoint.cpp DataGraphPointParams.h
    ICONS       icons/DataGraphPoint.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
