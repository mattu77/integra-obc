# The PieValues (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(PieValues
    ID          org.integra.obc.pievalues
    VERSION     1.0.0
    DESCRIPTION "PieValues (Presenter: the values of up to 20 pie slices)"
    CLASSES     CONTAINER_FUNCTION:PieValues
    SOURCES     PieValues.cpp PieValuesParams.h
    ICONS       icons/PieValues.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
