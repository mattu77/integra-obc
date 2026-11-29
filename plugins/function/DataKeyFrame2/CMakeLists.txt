# The DataKeyFrame2 plugin module (PDP).
obc_add_plugin(DataKeyFrame2
    ID          org.integra.obc.datakeyframe2
    VERSION     1.0.0
    DESCRIPTION "DataKeyFrame2 (a data field into a named keyframe)"
    CLASSES     CONTAINER_FUNCTION:DataKeyFrame2
    SOURCES     DataKeyFrame2.cpp DataKeyFrame2Params.h
    ICONS       icons/DataKeyFrame2.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1" "DATA 1")
