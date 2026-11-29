# The Icosahedron plugin module (PB4B§1).
obc_add_plugin(Icosahedron
    ID          org.integra.obc.icosahedron
    VERSION     1.0.0
    DESCRIPTION "Icosahedron geometry (subdivided, flat or spherical)"
    CLASSES     GEOMETRY:Icosahedron
    SOURCES     Icosahedron.cpp IcosahedronParams.h
    ICONS       icons/Icosahedron.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
