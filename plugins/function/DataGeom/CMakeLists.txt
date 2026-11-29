# The DataGeom plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataGeom
    ID          org.integra.obc.datageom
    VERSION     1.0.0
    DESCRIPTION "DataGeom (a data field selects a geometry)"
    CLASSES     CONTAINER_FUNCTION:DataGeom
    SOURCES     DataGeom.cpp DataGeomParams.h
    ICONS       icons/DataGeom.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
