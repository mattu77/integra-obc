# The PathFinder plugin module (specs/plugins/b4e.md PB4E§11; added by CFxPlusPlus, PB4C§9).
obc_add_plugin(PathFinder
    ID          org.integra.obc.pathfinder
    VERSION     1.1.0
    DESCRIPTION "PathFinder (a Position path animation from a shape)"
    CLASSES     CONTAINER_FUNCTION:PathFinder
    SOURCES     PathFinder.cpp PathFinderParams.h
    ICONS       icons/PathFinder.svg
    LINK        obc_containerfx
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
