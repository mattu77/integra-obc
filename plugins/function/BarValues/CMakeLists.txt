# The BarValues (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(BarValues
    ID          org.integra.obc.barvalues
    VERSION     1.0.0
    DESCRIPTION "BarValues (Presenter: the values of up to 25 bars)"
    CLASSES     CONTAINER_FUNCTION:BarValues
    SOURCES     BarValues.cpp BarValuesParams.h
    ICONS       icons/BarValues.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
