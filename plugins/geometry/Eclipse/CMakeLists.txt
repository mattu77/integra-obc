# The Eclipse plugin module (PB4B§3).
obc_add_plugin(Eclipse
    ID          org.integra.obc.eclipse
    VERSION     1.0.0
    DESCRIPTION "Eclipse geometry (elliptic ring sector with an offset hole)"
    CLASSES     GEOMETRY:Eclipse
    SOURCES     Eclipse.cpp EclipseParams.h
    ICONS       icons/Eclipse.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
