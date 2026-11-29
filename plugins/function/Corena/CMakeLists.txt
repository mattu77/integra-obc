# The Corena plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Corena
    ID          org.integra.obc.corena
    VERSION     1.0.0
    DESCRIPTION "Corena (renames the children with an index)"
    CLASSES     CONTAINER_FUNCTION:Corena
    SOURCES     Corena.cpp CorenaParams.h
    ICONS       icons/Corena.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 3")
