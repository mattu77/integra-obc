# The Nquad plugin module (PB4B§2).
obc_add_plugin(Nquad
    ID          org.integra.obc.nquad
    VERSION     1.0.0
    DESCRIPTION "N Quad geometry (tessellated trapezoid with shear, depth, crop and border)"
    CLASSES     GEOMETRY:Nquad
    SOURCES     Nquad.cpp NquadParams.h
    ICONS       icons/Nquad.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
