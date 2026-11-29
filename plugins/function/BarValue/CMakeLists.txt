# The BarValue (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(BarValue
    ID          org.integra.obc.barvalue
    VERSION     1.0.0
    DESCRIPTION "BarValue (Presenter: one value for the bars below)"
    CLASSES     CONTAINER_FUNCTION:BarValue
    SOURCES     BarValue.cpp BarValueParams.h
    ICONS       icons/BarValue.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
