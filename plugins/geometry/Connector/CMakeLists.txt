# The Connector plugin module (PB4B§10).
obc_add_plugin(Connector
    ID          org.integra.obc.connector
    VERSION     1.0.0
    DESCRIPTION "Connector geometry (a line between two containers, built with the scene)"
    CLASSES     GEOMETRY:Connector
    SOURCES     Connector.cpp ConnectorParams.h
    ICONS       icons/Connector.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1" "SCEN 1")
