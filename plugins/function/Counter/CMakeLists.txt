# The Counter plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(Counter
    ID          org.integra.obc.counter
    VERSION     1.0.0
    DESCRIPTION "Counter (its number as the container text)"
    CLASSES     CONTAINER_FUNCTION:Counter
    SOURCES     Counter.cpp CounterParams.h
    ICONS       icons/Counter.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
