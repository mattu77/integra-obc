# The DataMultiParam plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataMultiParam
    ID          org.integra.obc.datamultiparam
    VERSION     1.0.0
    DESCRIPTION "DataMultiParam (several parameters from one data field)"
    CLASSES     CONTAINER_FUNCTION:DataMultiParam
    SOURCES     DataMultiParam.cpp DataMultiParamParams.h
    ICONS       icons/DataMultiParam.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
