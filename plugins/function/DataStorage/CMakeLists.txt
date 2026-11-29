# The DataStorage (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataStorage
    ID          org.integra.obc.datastorage
    VERSION     1.0.0
    DESCRIPTION "DataStorage (strings into the shared-memory map)"
    CLASSES     CONTAINER_FUNCTION:DataStorage
    SOURCES     DataStorage.cpp DataStorageParams.h
    ICONS       icons/DataStorage.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "DATA 4")
