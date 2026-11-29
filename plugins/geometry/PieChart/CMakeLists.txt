# The PieChart (PB4M§7) plugin module (specs/plugins/b4m.md).
obc_add_plugin(PieChart
    ID          org.integra.obc.piechart
    VERSION     1.0.0
    DESCRIPTION "PieChart geometry (VisualDataTools pie from a data string)"
    CLASSES     GEOMETRY:PieChart
    SOURCES     PieChart.cpp PieChartParams.h
    ICONS       icons/PieChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
