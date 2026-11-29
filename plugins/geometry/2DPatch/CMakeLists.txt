# The 2DPatch plugin module (PB4B§13).
obc_add_plugin(2DPatch
    ID          org.integra.obc.2dpatch
    VERSION     1.0.0
    DESCRIPTION "2D Patch geometry (Coons patch over editable boundary points)"
    CLASSES     GEOMETRY:2DPatch
    SOURCES     2DPatch.cpp 2DPatchParams.h
    ICONS       icons/2DPatch.svg
    LINK        obc_geomkit
    REQUIRES    "CORE 1" "PARM 1" "GEOM 1")
