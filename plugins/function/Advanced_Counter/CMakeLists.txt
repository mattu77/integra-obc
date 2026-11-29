# The Advanced_Counter plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(Advanced_Counter
    ID          org.integra.obc.advanced_counter
    VERSION     1.0.0
    DESCRIPTION "Advanced Counter function (a formatted number as its text)"
    CLASSES     CONTAINER_FUNCTION:Advanced_Counter
    SOURCES     Advanced_Counter.cpp Advanced_CounterParams.h CounterFormat.cpp CounterFormat.h
    ICONS       icons/Advanced_Counter.svg
    LINK        obc_layout
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1")
