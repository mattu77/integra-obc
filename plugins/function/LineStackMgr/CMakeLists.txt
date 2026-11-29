# The LineStackMgr (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(LineStackMgr
    ID          org.integra.obc.linestackmgr
    VERSION     1.0.0
    DESCRIPTION "Line Stack manager (stacked line charts)"
    CLASSES     CONTAINER_FUNCTION:LineStackMgr
    SOURCES     LineStackMgr.cpp LineStackMgrParams.h
    ICONS       icons/LineStackMgr.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
