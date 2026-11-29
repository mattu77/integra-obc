# The Parlament plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(Parlament
    ID          org.integra.obc.parlament
    VERSION     1.0.0
    DESCRIPTION "Parlament (seats on concentric arcs)"
    CLASSES     CONTAINER_FUNCTION:Parlament
    SOURCES     Parlament.cpp ParlamentParams.h ParlamentLayout.h
    ICONS       icons/Parlament.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
