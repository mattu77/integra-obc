# The ControlDatapool plugin module (specs/plugins/c4.md PC4C).
obc_add_plugin(ControlDatapool
    ID          org.integra.obc.controldatapool
    VERSION     1.0.0
    DESCRIPTION "ControlDatapool (a template field written to a DataPool field)"
    CLASSES     CONTAINER_FUNCTION:ControlDatapool
    SOURCES     ControlDatapool.cpp ControlDatapoolParams.h
    ICONS       icons/ControlDatapool.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
