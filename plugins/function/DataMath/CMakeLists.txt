# The DataMath plugin module (PDP).
obc_add_plugin(DataMath
    ID          org.integra.obc.datamath
    VERSION     1.0.0
    DESCRIPTION "DataMath (arithmetic on data fields)"
    CLASSES     CONTAINER_FUNCTION:DataMath
    SOURCES     DataMath.cpp DataMathParams.h
    ICONS       icons/DataMath.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
