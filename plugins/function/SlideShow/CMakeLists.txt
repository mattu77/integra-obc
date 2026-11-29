# The SlideShow plugin module (specs/plugins/b4h.md PB4H).
obc_add_plugin(SlideShow
    ID          org.integra.obc.slideshow
    VERSION     1.0.0
    DESCRIPTION "Slideshow (blends the children in turn)"
    CLASSES     CONTAINER_FUNCTION:SlideShow
    SOURCES     SlideShow.cpp SlideShowParams.h
    ICONS       icons/SlideShow.svg
    LINK        obc_texturekit
    REQUIRES    "CORE 1" "PARM 1" "SCEN 5")
