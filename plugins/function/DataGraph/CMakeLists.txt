# The DataGraph (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataGraph
    ID          org.integra.obc.datagraph
    VERSION     1.0.0
    DESCRIPTION "DataGraph (a data field to the points of a Graph)"
    CLASSES     CONTAINER_FUNCTION:DataGraph
    SOURCES     DataGraph.cpp DataGraphParams.h
    ICONS       icons/DataGraph.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
