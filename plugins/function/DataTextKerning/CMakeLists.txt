# The DataTextKerning plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataTextKerning
    ID          org.integra.obc.datatextkerning
    VERSION     1.0.0
    DESCRIPTION "DataTextKerning (a data field into the text kerning)"
    CLASSES     CONTAINER_FUNCTION:DataTextKerning
    SOURCES     DataTextKerning.cpp DataTextKerningParams.h
    ICONS       icons/DataTextKerning.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
