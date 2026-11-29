# The Bar (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(Bar
    ID          org.integra.obc.bar
    VERSION     1.0.0
    DESCRIPTION "Bar (Presenter: a value mapped onto its container)"
    CLASSES     CONTAINER_FUNCTION:Bar
    SOURCES     Bar.cpp BarParams.h
    ICONS       icons/Bar.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
