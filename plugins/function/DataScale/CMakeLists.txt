# The DataScale plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataScale
    ID          org.integra.obc.datascale
    VERSION     1.0.0
    DESCRIPTION "DataScale (a data field into the scaling)"
    CLASSES     CONTAINER_FUNCTION:DataScale
    SOURCES     DataScale.cpp DataScaleParams.h
    ICONS       icons/DataScale.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
