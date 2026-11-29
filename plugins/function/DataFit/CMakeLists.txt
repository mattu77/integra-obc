# The DataFit (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataFit
    ID          org.integra.obc.datafit
    VERSION     1.0.0
    DESCRIPTION "DataFit (maps shared-memory number lists)"
    CLASSES     CONTAINER_FUNCTION:DataFit
    SOURCES     DataFit.cpp DataFitParams.h
    ICONS       icons/DataFit.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "DATA 4")
