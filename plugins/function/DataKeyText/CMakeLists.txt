# The DataKeyText plugin module (specs/plugins/b4j.md PB4J).
obc_add_plugin(DataKeyText
    ID          org.integra.obc.datakeytext
    VERSION     1.0.0
    DESCRIPTION "DataKeyText (keyboard text input)"
    CLASSES     CONTAINER_FUNCTION:DataKeyText
    SOURCES     DataKeyText.cpp DataKeyTextParams.h
    ICONS       icons/DataKeyText.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
