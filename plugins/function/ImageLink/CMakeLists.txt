# The ImageLink plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(ImageLink
    ID          org.integra.obc.imagelink
    VERSION     1.0.0
    DESCRIPTION "Imagelink (links the texture image to other containers)"
    CLASSES     CONTAINER_FUNCTION:ImageLink
    SOURCES     ImageLink.cpp ImageLinkParams.h
    ICONS       icons/ImageLink.svg
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
