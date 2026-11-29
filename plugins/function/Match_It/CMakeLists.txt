# The Match_It plugin module (specs/plugins/b4e.md PB4E).
obc_add_plugin(Match_It
    ID          org.integra.obc.match_it
    VERSION     1.0.0
    DESCRIPTION "Match It (places the container in front of the camera)"
    CLASSES     CONTAINER_FUNCTION:Match_It
    SOURCES     Match_It.cpp Match_ItParams.h
    ICONS       icons/Match_It.svg
    LINK        obc_containertools
    REQUIRES    "CORE 1" "PARM 1" "SCEN 4")
