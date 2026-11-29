# The Cora plugin module (PB2T / PB2E / PB2G).
obc_add_plugin(Cora
    ID          org.integra.obc.cora
    VERSION     1.0.0
    DESCRIPTION "Cora (sorts the children of its container)"
    CLASSES     CONTAINER_FUNCTION:Cora
    SOURCES     Cora.cpp CoraParams.h
    ICONS       icons/Cora.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 2")
