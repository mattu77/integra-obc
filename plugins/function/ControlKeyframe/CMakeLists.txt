# The ControlKeyframe plugin module (PCT).
obc_add_plugin(ControlKeyframe
    ID          org.integra.obc.controlkeyframe
    VERSION     1.0.0
    DESCRIPTION "ControlKeyframe (a template field for a named keyframe)"
    CLASSES     CONTAINER_FUNCTION:ControlKeyframe
    SOURCES     ControlKeyframe.cpp ControlKeyframeParams.h
    ICONS       icons/ControlKeyframe.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
