# The Rectangle plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Rectangle
    ID          org.integra.obc.rectangle
    VERSION     1.0.0
    DESCRIPTION "Rectangle geometry (tessellated, bevelled, vertex colours)"
    CLASSES     GEOMETRY:Rectangle
    SOURCES     Rectangle.cpp RectangleParams.h
    ICONS       icons/Rectangle.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
