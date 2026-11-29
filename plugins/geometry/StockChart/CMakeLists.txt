# The StockChart (PB4M§8) plugin module (specs/plugins/b4m.md).
obc_add_plugin(StockChart
    ID          org.integra.obc.stockchart
    VERSION     1.0.0
    DESCRIPTION "StockChart geometry (VisualDataTools candles from open / close / high / low)"
    CLASSES     GEOMETRY:StockChart
    SOURCES     StockChart.cpp StockChartParams.h
    ICONS       icons/StockChart.svg
    LINK        obc_charts
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
