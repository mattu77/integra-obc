# The 2DRibbon plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(2DRibbon
    ID          org.integra.obc.2dribbon
    VERSION     1.0.0
    DESCRIPTION "2D Ribbon geometry (a spline band, outline or filled area)"
    CLASSES     GEOMETRY:2DRibbon
    SOURCES     2DRibbon.cpp 2DRibbonParams.h
    ICONS       icons/2DRibbon.svg
    LINK        obc_geomkit obc_ribbon
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
