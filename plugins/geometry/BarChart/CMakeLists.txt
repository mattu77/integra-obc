# The BarChart (PB4M§4) plugin module (specs/plugins/b4m.md).
obc_add_plugin(BarChart
    ID          org.integra.obc.barchart
    VERSION     1.0.0
    DESCRIPTION "BarChart geometry (VisualDataTools bars from a data string)"
    CLASSES     GEOMETRY:BarChart
    SOURCES     BarChart.cpp BarChartParams.h
    ICONS       icons/BarChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
