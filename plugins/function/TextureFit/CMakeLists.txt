# The TextureFit plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(TextureFit
    ID          org.integra.obc.texturefit
    VERSION     1.0.0
    DESCRIPTION "TextureFit (texture fit reference size)"
    CLASSES     CONTAINER_FUNCTION:TextureFit
    SOURCES     TextureFit.cpp TextureFitParams.h
    ICONS       icons/TextureFit.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
