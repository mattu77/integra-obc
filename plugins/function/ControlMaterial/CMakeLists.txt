# The ControlMaterial plugin module (PC3).
obc_add_plugin(ControlMaterial
    ID          org.integra.obc.controlmaterial
    VERSION     1.0.0
    DESCRIPTION "ControlMaterial (a template field for the container material)"
    CLASSES     CONTAINER_FUNCTION:ControlMaterial
    SOURCES     ControlMaterial.cpp ControlMaterialParams.h
    ICONS       icons/ControlMaterial.svg
    LINK        obc_datakit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 1" "DATA 1" "CMND 1")
