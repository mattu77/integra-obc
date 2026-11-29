# The BarStackMgr (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(BarStackMgr
    ID          org.integra.obc.barstackmgr
    VERSION     1.0.0
    DESCRIPTION "Bar Stack manager (stacked bar charts)"
    CLASSES     CONTAINER_FUNCTION:BarStackMgr
    SOURCES     BarStackMgr.cpp BarStackMgrParams.h
    ICONS       icons/BarStackMgr.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
