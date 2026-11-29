# The DataLabel (PB4N) plugin module (specs/plugins/b4n.md).
obc_add_plugin(DataLabel
    ID          org.integra.obc.datalabel
    VERSION     1.0.0
    DESCRIPTION "DataLabel (data values as label texts and positions)"
    CLASSES     CONTAINER_FUNCTION:DataLabel
    SOURCES     DataLabel.cpp DataLabelParams.h
    ICONS       icons/DataLabel.svg
    LINK        obc_datakit obc_charts
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 4" "CMND 1")
