# The DataAlpha plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataAlpha
    ID          org.integra.obc.dataalpha
    VERSION     1.0.0
    DESCRIPTION "DataAlpha (a data field into the alpha)"
    CLASSES     CONTAINER_FUNCTION:DataAlpha
    SOURCES     DataAlpha.cpp DataAlphaParams.h
    ICONS       icons/DataAlpha.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
