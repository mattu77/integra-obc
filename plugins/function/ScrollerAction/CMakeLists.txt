# The ScrollerAction (PB4M§11) plugin module (specs/plugins/b4m.md).
obc_add_plugin(ScrollerAction
    ID          org.integra.obc.scrolleraction
    VERSION     1.0.0
    DESCRIPTION "ScrollerAction (director actions of a Scroller element; inert)"
    CLASSES     CONTAINER_FUNCTION:ScrollerAction
    SOURCES     ScrollerAction.cpp ScrollerActionParams.h
    ICONS       icons/ScrollerAction.svg
    REQUIRES    "CORE 1" "PARM 1")
