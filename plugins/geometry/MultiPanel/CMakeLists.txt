# The MultiPanel plugin module (PB2G§1).
obc_add_plugin(MultiPanel
    ID          org.integra.obc.multipanel
    VERSION     1.0.0
    DESCRIPTION "MultiPanel geometry (bent video-wall panel)"
    CLASSES     GEOMETRY:MultiPanel
    SOURCES     MultiPanel.cpp MultiPanelParams.h
    ICONS       icons/MultiPanel.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
