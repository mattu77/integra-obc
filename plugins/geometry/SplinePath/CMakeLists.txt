# The SplinePath plugin module (PB4B§11).
obc_add_plugin(SplinePath
    ID          org.integra.obc.splinepath
    VERSION     1.0.0
    DESCRIPTION "Spline Path geometry (tube or band along editable nodes)"
    CLASSES     GEOMETRY:SplinePath
    SOURCES     SplinePath.cpp SplinePathParams.h
    ICONS       icons/SplinePath.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
