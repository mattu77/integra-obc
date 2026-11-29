# The ImageMask plugin module (specs/plugins/sdk/migration.md SKM§2.2).
obc_add_plugin(ImageMask
    ID          org.integra.obc.imagemask
    VERSION     1.0.0
    DESCRIPTION "Image Mask shader (an image as an alpha mask)"
    CLASSES     SHADER:ImageMask
    SOURCES     ImageMask.cpp ImageMaskParams.h
    ICONS       icons/ImageMask.svg
    STAGES      stages/ImageMask.glsl
    REQUIRES    "CORE 1" "PARM 1" "GSTG 1" "ASST 1")
