# The Fade_Rectangle plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Fade_Rectangle
    ID          org.integra.obc.fade_rectangle
    VERSION     1.0.0
    DESCRIPTION "Fade Rectangle geometry (a rectangle with fading borders)"
    CLASSES     GEOMETRY:Fade_Rectangle
    SOURCES     Fade_Rectangle.cpp Fade_RectangleParams.h
    ICONS       icons/Fade_Rectangle.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
