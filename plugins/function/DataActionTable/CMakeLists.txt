# The DataActionTable plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataActionTable
    ID          org.integra.obc.dataactiontable
    VERSION     1.0.0
    DESCRIPTION "DataActionTable (runs the action of the row a data value matches)"
    CLASSES     CONTAINER_FUNCTION:DataActionTable
    SOURCES     DataActionTable.cpp DataActionTableParams.h
    ICONS       icons/DataActionTable.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
