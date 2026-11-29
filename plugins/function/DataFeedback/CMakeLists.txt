# The DataFeedback plugin module (specs/plugins/b4k.md PB4K).
obc_add_plugin(DataFeedback
    ID          org.integra.obc.datafeedback
    VERSION     1.0.0
    DESCRIPTION "DataFeedback (a data field to a network destination)"
    CLASSES     CONTAINER_FUNCTION:DataFeedback
    SOURCES     DataFeedback.cpp DataFeedbackParams.h
    ICONS       icons/DataFeedback.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
