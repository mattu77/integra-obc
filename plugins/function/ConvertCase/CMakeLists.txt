# The ConvertCase plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(ConvertCase
    ID          org.integra.obc.convertcase
    VERSION     1.0.0
    DESCRIPTION "ConvertCase (its text upper- or lower-cased into the container text)"
    CLASSES     CONTAINER_FUNCTION:ConvertCase
    SOURCES     ConvertCase.cpp ConvertCaseParams.h
    ICONS       icons/ConvertCase.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
