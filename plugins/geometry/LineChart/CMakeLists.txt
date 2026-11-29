# The LineChart (PB4M§5) plugin module (specs/plugins/b4m.md).
obc_add_plugin(LineChart
    ID          org.integra.obc.linechart
    VERSION     1.0.0
    DESCRIPTION "LineChart geometry (VisualDataTools line from a data string)"
    CLASSES     GEOMETRY:LineChart
    SOURCES     LineChart.cpp LineChartParams.h
    ICONS       icons/LineChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
