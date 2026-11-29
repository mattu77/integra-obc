# The DataDirector plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataDirector
    ID          org.integra.obc.datadirector
    VERSION     1.0.0
    DESCRIPTION "DataDirector (a data field starts / stops a director)"
    CLASSES     CONTAINER_FUNCTION:DataDirector
    SOURCES     DataDirector.cpp DataDirectorParams.h
    ICONS       icons/DataDirector.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
