# The ControlText plugin module (PCT).
obc_add_plugin(ControlText
    ID          org.integra.obc.controltext
    VERSION     1.0.0
    DESCRIPTION "ControlText (a template field for a text)"
    CLASSES     CONTAINER_FUNCTION:ControlText
    SOURCES     ControlText.cpp ControlTextParams.h
    ICONS       icons/ControlText.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
