# The DataMathObject plugin module (specs/plugins/b4i.md PB4I).
obc_add_plugin(DataMathObject
    ID          org.integra.obc.datamathobject
    VERSION     1.0.0
    DESCRIPTION "DataMathObject (an operation on data fields)"
    CLASSES     CONTAINER_FUNCTION:DataMathObject
    SOURCES     DataMathObject.cpp DataMathObjectParams.h
    ICONS       icons/DataMathObject.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
