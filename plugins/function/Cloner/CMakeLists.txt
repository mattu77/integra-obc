# The Cloner plugin module (specs/plugins/b4c.md PB4C§10).
obc_add_plugin(Cloner
    ID          org.integra.obc.cloner
    VERSION     1.0.0
    DESCRIPTION "Cloner (copies of the first child in a matrix, ellipse or sphere)"
    CLASSES     CONTAINER_FUNCTION:Cloner
    SOURCES     Cloner.cpp ClonerParams.h
    ICONS       icons/Cloner.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 3")
