# The Magnify plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Magnify
    ID          org.integra.obc.magnify
    VERSION     1.0.0
    DESCRIPTION "Magnify (draws the source texture magnified)"
    CLASSES     CONTAINER_FUNCTION:Magnify
    SOURCES     Magnify.cpp MagnifyParams.h
    ICONS       icons/Magnify.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
