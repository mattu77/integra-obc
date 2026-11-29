# The DataMaterialGradient plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataMaterialGradient
    ID          org.integra.obc.datamaterialgradient
    VERSION     1.0.0
    DESCRIPTION "DataMaterialGradient (a data field into a material colour)"
    CLASSES     CONTAINER_FUNCTION:DataMaterialGradient
    SOURCES     DataMaterialGradient.cpp DataMaterialGradientParams.h
    ICONS       icons/DataMaterialGradient.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1" "ASST 1")
