# The ScatterChart (PB4M§10) plugin module (specs/plugins/b4m.md).
obc_add_plugin(ScatterChart
    ID          org.integra.obc.scatterchart
    VERSION     1.0.0
    DESCRIPTION "ScatterChart geometry (copies of a template at the data points)"
    CLASSES     GEOMETRY:ScatterChart
    SOURCES     ScatterChart.cpp ScatterChartParams.h
    ICONS       icons/ScatterChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "GEOM 1")
