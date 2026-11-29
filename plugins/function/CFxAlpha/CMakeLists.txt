# The CFxAlpha plugin module (PB2E / PB2T).
obc_add_plugin(CFxAlpha
    ID          org.integra.obc.cfxalpha
    VERSION     1.0.0
    DESCRIPTION "CFxAlpha container effect (fades the children in sequence)"
    CLASSES     CONTAINER_FUNCTION:CFxAlpha
    SOURCES     CFxAlpha.cpp CFxAlphaParams.h
    ICONS       icons/CFxAlpha.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
