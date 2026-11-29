# The DataMaterial plugin module (PDP).
obc_add_plugin(DataMaterial
    ID          org.integra.obc.datamaterial
    VERSION     1.0.0
    DESCRIPTION "DataMaterial (a data field into the material)"
    CLASSES     CONTAINER_FUNCTION:DataMaterial
    SOURCES     DataMaterial.cpp DataMaterialParams.h
    ICONS       icons/DataMaterial.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1" "DATA 1")
