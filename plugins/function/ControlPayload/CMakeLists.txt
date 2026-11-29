# The ControlPayload plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlPayload
    ID          org.integra.obc.controlpayload
    VERSION     1.0.0
    DESCRIPTION "ControlPayload (a template field that distributes a payload to the fields below)"
    CLASSES     CONTAINER_FUNCTION:ControlPayload
    SOURCES     ControlPayload.cpp ControlPayloadParams.h
    ICONS       icons/ControlPayload.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
