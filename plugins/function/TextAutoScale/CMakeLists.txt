# The TextAutoScale plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(TextAutoScale
    ID          org.integra.obc.textautoscale
    VERSION     1.0.0
    DESCRIPTION "Text Auto Scale (scales a text into its text box)"
    CLASSES     CONTAINER_FUNCTION:TextAutoScale
    SOURCES     TextAutoScale.cpp TextAutoScaleParams.h
    ICONS       icons/TextAutoScale.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
