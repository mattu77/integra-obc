# The DataStructure plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(DataStructure
    ID          org.integra.obc.datastructure
    VERSION     1.0.0
    DESCRIPTION "DataStructure (registers a DataPool structure field)"
    CLASSES     CONTAINER_FUNCTION:DataStructure
    SOURCES     DataStructure.cpp DataStructureParams.h
    ICONS       icons/DataStructure.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 3")
