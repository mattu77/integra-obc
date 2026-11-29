# The DataMaterialIndex plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataMaterialIndex
    ID          org.integra.obc.datamaterialindex
    VERSION     1.0.0
    DESCRIPTION "DataMaterialIndex (a data field selects a material row)"
    CLASSES     CONTAINER_FUNCTION:DataMaterialIndex
    SOURCES     DataMaterialIndex.cpp DataMaterialIndexParams.h
    ICONS       icons/DataMaterialIndex.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
