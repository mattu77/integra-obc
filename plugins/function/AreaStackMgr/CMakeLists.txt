# The AreaStackMgr (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(AreaStackMgr
    ID          org.integra.obc.areastackmgr
    VERSION     1.0.0
    DESCRIPTION "Area Stack manager (stacked area charts)"
    CLASSES     CONTAINER_FUNCTION:AreaStackMgr
    SOURCES     AreaStackMgr.cpp AreaStackMgrParams.h
    ICONS       icons/AreaStackMgr.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
