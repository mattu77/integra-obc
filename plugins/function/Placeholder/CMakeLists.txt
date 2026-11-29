# The Placeholder plugin module (PC3).
obc_add_plugin(Placeholder
    ID          org.integra.obc.placeholder
    VERSION     1.0.0
    DESCRIPTION "Placeholder (marks a compositing placeholder container)"
    CLASSES     CONTAINER_FUNCTION:Placeholder
    SOURCES     Placeholder.cpp PlaceholderParams.h
    ICONS       icons/Placeholder.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
