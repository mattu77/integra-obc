# The DataLookup plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataLookup
    ID          org.integra.obc.datalookup
    VERSION     1.0.0
    DESCRIPTION "DataLookup (a lookup in DataPool objects)"
    CLASSES     CONTAINER_FUNCTION:DataLookup
    SOURCES     DataLookup.cpp DataLookupParams.h
    ICONS       icons/DataLookup.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
