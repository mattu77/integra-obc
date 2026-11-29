# The System_time plugin module (specs/plugins/b4d.md PB4D).
obc_add_plugin(System_time
    ID          org.integra.obc.system_time
    VERSION     1.0.0
    DESCRIPTION "System Time (the formatted wall clock as the container text)"
    CLASSES     CONTAINER_FUNCTION:System_time
    SOURCES     System_time.cpp System_timeParams.h
    ICONS       icons/System_time.svg
    LINK        obc_texttools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "ANIM 2")
