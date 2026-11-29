# The TrioScrollElement (PB4M§12) plugin module (specs/plugins/b4m.md).
obc_add_plugin(TrioScrollElement
    ID          org.integra.obc.trioscrollelement
    VERSION     1.0.0
    DESCRIPTION "TrioScrollElement (spaces and easepoints of a TrioScroll element)"
    CLASSES     CONTAINER_FUNCTION:TrioScrollElement
    SOURCES     TrioScrollElement.cpp TrioScrollElementParams.h
    ICONS       icons/TrioScrollElement.svg
    REQUIRES    "CORE 1" "PARM 1")
