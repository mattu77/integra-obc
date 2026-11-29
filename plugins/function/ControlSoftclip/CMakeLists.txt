# The ControlSoftclip plugin module (PC3).
obc_add_plugin(ControlSoftclip
    ID          org.integra.obc.controlsoftclip
    VERSION     1.0.0
    DESCRIPTION "ControlSoftclip (a template field for the SoftClip of its container)"
    CLASSES     CONTAINER_FUNCTION:ControlSoftclip
    SOURCES     ControlSoftclip.cpp ControlSoftclipParams.h
    ICONS       icons/ControlSoftclip.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
