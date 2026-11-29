# The DataNumber plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataNumber
    ID          org.integra.obc.datanumber
    VERSION     1.0.0
    DESCRIPTION "DataNumber (a data field as a formatted number text)"
    CLASSES     CONTAINER_FUNCTION:DataNumber
    SOURCES     DataNumber.cpp DataNumberParams.h
    ICONS       icons/DataNumber.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
