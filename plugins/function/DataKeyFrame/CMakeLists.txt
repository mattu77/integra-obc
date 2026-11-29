# The DataKeyFrame plugin module (PDP).
obc_add_plugin(DataKeyFrame
    ID          org.integra.obc.datakeyframe
    VERSION     1.0.0
    DESCRIPTION "DataKeyFrame (a data field into a named keyframe)"
    CLASSES     CONTAINER_FUNCTION:DataKeyFrame
    SOURCES     DataKeyFrame.cpp DataKeyFrameParams.h
    ICONS       icons/DataKeyFrame.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1" "DATA 1")
