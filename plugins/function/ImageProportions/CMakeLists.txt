# The ImageProportions plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(ImageProportions
    ID          org.integra.obc.imageproportions
    VERSION     1.0.0
    DESCRIPTION "ImageProp (aspect-correct texture mapping)"
    CLASSES     CONTAINER_FUNCTION:ImageProportions
    SOURCES     ImageProportions.cpp ImageProportionsParams.h
    ICONS       icons/ImageProportions.svg
    LINK        obc_texturekit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
