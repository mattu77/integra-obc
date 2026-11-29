# The Spring plugin module (PB4B§6).
obc_add_plugin(Spring
    ID          org.integra.obc.spring
    VERSION     1.0.0
    DESCRIPTION "Spring geometry (helical tube with caps)"
    CLASSES     GEOMETRY:Spring
    SOURCES     Spring.cpp SpringParams.h
    ICONS       icons/Spring.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
