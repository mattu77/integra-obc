# The DataParameter plugin module (PDP).
obc_add_plugin(DataParameter
    ID          org.integra.obc.dataparameter
    VERSION     1.0.0
    DESCRIPTION "DataParameter (a data field into a plugin parameter)"
    CLASSES     CONTAINER_FUNCTION:DataParameter
    SOURCES     DataParameter.cpp DataParameterParams.h
    ICONS       icons/DataParameter.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
