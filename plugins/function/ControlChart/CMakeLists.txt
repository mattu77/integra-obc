# The ControlChart (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(ControlChart
    ID          org.integra.obc.controlchart
    VERSION     1.0.0
    DESCRIPTION "ControlChart (a template list field for a chart)"
    CLASSES     CONTAINER_FUNCTION:ControlChart
    SOURCES     ControlChart.cpp ControlChartParams.h
    ICONS       icons/ControlChart.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
