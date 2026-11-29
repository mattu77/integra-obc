# The Cobra plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Cobra
    ID          org.integra.obc.cobra
    VERSION     1.0.0
    DESCRIPTION "Cobra (renames containers by search and replace)"
    CLASSES     CONTAINER_FUNCTION:Cobra
    SOURCES     Cobra.cpp CobraParams.h
    ICONS       icons/Cobra.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 3")
