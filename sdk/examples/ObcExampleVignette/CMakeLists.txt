# A post-scene render pass with its own shader pack (SKB§7). A v1 host has no
# post-scene hook yet: the class is refused with "GPU hook not available"
# until the renderer implements it (SKA§10.3).
cmake_minimum_required(VERSION 3.21)
project(ObcExampleVignette LANGUAGES CXX)
find_package(OBCPluginSDK 1.0 REQUIRED)

obc_add_plugin(ObcExampleVignette
    ID          org.integra.obc.example.vignette
    VERSION     1.0.0
    DESCRIPTION "Example scene plugin: a vignette post effect"
    CLASSES     SCENE_FUNCTION:ObcExampleVignette
    SOURCES     ObcExampleVignette.cpp
    ICONS       icons/ObcExampleVignette.svg
    SHADERS     shaders/vignette.frag)
