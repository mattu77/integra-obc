# The LightBlur plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(LightBlur
    ID          org.integra.obc.lightblur
    VERSION     1.0.0
    DESCRIPTION "Light Blur (generated light spot texture)"
    CLASSES     CONTAINER_FUNCTION:LightBlur
    SOURCES     LightBlur.cpp LightBlurParams.h
    ICONS       icons/LightBlur.svg
    LINK        obc_texturekit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
