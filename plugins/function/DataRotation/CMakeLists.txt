# The DataRotation plugin module (PDP).
obc_add_plugin(DataRotation
    ID          org.integra.obc.datarotation
    VERSION     1.0.0
    DESCRIPTION "DataRotation (a data field into the rotation)"
    CLASSES     CONTAINER_FUNCTION:DataRotation
    SOURCES     DataRotation.cpp DataRotationParams.h
    ICONS       icons/DataRotation.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
