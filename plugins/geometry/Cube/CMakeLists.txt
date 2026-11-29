# The Cube plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Cube
    ID          org.integra.obc.cube
    VERSION     1.0.0
    DESCRIPTION "Cube geometry (tessellated, chamfered)"
    CLASSES     GEOMETRY:Cube
    SOURCES     Cube.cpp CubeParams.h
    ICONS       icons/Cube.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
