# The Omo plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Omo
    ID          org.integra.obc.omo
    VERSION     1.0.0
    DESCRIPTION "Omo function (one visible child)"
    CLASSES     CONTAINER_FUNCTION:Omo
    SOURCES     Omo.cpp OmoParams.h
    ICONS       icons/Omo.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
