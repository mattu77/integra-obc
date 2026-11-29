# The Noise plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(Noise
    ID          org.integra.obc.noise
    VERSION     1.0.0
    DESCRIPTION "Noise (generated noise texture)"
    CLASSES     CONTAINER_FUNCTION:Noise
    SOURCES     Noise.cpp NoiseParams.h
    ICONS       icons/Noise.svg
    LINK        obc_texturekit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
