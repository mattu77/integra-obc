# The DataMaterialTable plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataMaterialTable
    ID          org.integra.obc.datamaterialtable
    VERSION     1.0.0
    DESCRIPTION "DataMaterialTable (the material rows of DataMaterialIndex)"
    CLASSES     SCENE_FUNCTION:DataMaterialTable
    SOURCES     DataMaterialTable.cpp DataMaterialTableParams.h
    ICONS       icons/DataMaterialTable.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
