# A shader-stage plugin built against the installed SDK (SKB§7); the stage is
# composed into the host's template and baked at build time when qsb is found.
cmake_minimum_required(VERSION 3.21)
project(ObcExampleTint LANGUAGES CXX)
find_package(OBCPluginSDK 1.0 REQUIRED)

obc_add_plugin(ObcExampleTint
    ID          org.integra.obc.example.tint
    VERSION     1.0.0
    DESCRIPTION "Example shader plugin: tints and fades with a mask image"
    CLASSES     SHADER:ObcExampleTint
    SOURCES     ObcExampleTint.cpp
    ICONS       icons/ObcExampleTint.svg
    STAGES      stages/ObcExampleTint.glsl)
