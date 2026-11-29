# The Filecard plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Filecard
    ID          org.integra.obc.filecard
    VERSION     1.0.0
    DESCRIPTION "Filecard geometry (a card with a tab)"
    CLASSES     GEOMETRY:Filecard
    SOURCES     Filecard.cpp FilecardParams.h
    ICONS       icons/Filecard.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
