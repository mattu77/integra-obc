# The JacK plugin module (PB2E / PB2T).
obc_add_plugin(JacK
    ID          org.integra.obc.jack
    VERSION     1.0.0
    DESCRIPTION "JacK clock / date text (drawn, not stored)"
    CLASSES     CONTAINER_FUNCTION:JacK
    SOURCES     JacK.cpp JacKParams.h JackFormat.cpp JackFormat.h
    ICONS       icons/JacK.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 2")
