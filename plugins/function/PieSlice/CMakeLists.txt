# The PieSlice (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(PieSlice
    ID          org.integra.obc.pieslice
    VERSION     1.0.0
    DESCRIPTION "PieSlice (Presenter: one slice of a pie)"
    CLASSES     CONTAINER_FUNCTION:PieSlice
    SOURCES     PieSlice.cpp PieSliceParams.h
    ICONS       icons/PieSlice.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "CMND 1")
