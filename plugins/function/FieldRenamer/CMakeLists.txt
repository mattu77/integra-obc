# The FieldRenamer plugin module (PC3).
obc_add_plugin(FieldRenamer
    ID          org.integra.obc.fieldrenamer
    VERSION     1.0.0
    DESCRIPTION "FieldRenamer (renames the Control plugins' field ids)"
    CLASSES     CONTAINER_FUNCTION:FieldRenamer
    SOURCES     FieldRenamer.cpp FieldRenamerParams.h
    ICONS       icons/FieldRenamer.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
