# The DataImport (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataImport
    ID          org.integra.obc.dataimport
    VERSION     1.0.0
    DESCRIPTION "DataImport (Excel / Access import; inert)"
    CLASSES     CONTAINER_FUNCTION:DataImport
    SOURCES     DataImport.cpp DataImportParams.h
    ICONS       icons/DataImport.svg
    REQUIRES    "CORE 1" "PARM 1")
