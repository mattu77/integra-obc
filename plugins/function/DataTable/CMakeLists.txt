# The DataTable plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataTable
    ID          org.integra.obc.datatable
    VERSION     1.0.0
    DESCRIPTION "DataTable (an array of .dp objects)"
    CLASSES     CONTAINER_FUNCTION:DataTable
    SOURCES     DataTable.cpp DataTableParams.h
    ICONS       icons/DataTable.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
