# The DataText plugin module (PDP).
obc_add_plugin(DataText
    ID          org.integra.obc.datatext
    VERSION     1.0.0
    DESCRIPTION "DataText (a data field into a text)"
    CLASSES     CONTAINER_FUNCTION:DataText
    SOURCES     DataText.cpp DataTextParams.h
    ICONS       icons/DataText.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1")
