# The AreaChart (PB4M§6) plugin module (specs/plugins/b4m.md).
obc_add_plugin(AreaChart
    ID          org.integra.obc.areachart
    VERSION     1.0.0
    DESCRIPTION "AreaChart geometry (VisualDataTools filled area from a data string)"
    CLASSES     GEOMETRY:AreaChart
    SOURCES     AreaChart.cpp AreaChartParams.h
    ICONS       icons/AreaChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
