# The MaxSizeLines plugin module (PB2T§1).
obc_add_plugin(MaxSizeLines
    ID          org.integra.obc.maxsizelines
    VERSION     1.0.0
    DESCRIPTION "MaxSizeLines function (scales every line to a common maximum width)"
    CLASSES     CONTAINER_FUNCTION:MaxSizeLines
    SOURCES     MaxSizeLines.cpp MaxSizeLinesParams.h
    ICONS       icons/MaxSizeLines.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
