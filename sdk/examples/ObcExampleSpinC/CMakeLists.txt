# The Spin example in plain C against obc/plugin.h only (SKB§7).
cmake_minimum_required(VERSION 3.21)
project(ObcExampleSpinC LANGUAGES C) # no C++ compiler needed: plugin.h is C99
find_package(OBCPluginSDK 1.0 REQUIRED)

obc_add_plugin(ObcExampleSpinC
    ID          org.integra.obc.example.spinc
    VERSION     1.0.0
    DESCRIPTION "Example function plugin in C: rotates its container"
    CLASSES     CONTAINER_FUNCTION:ObcExampleSpinC
    SOURCES     ObcExampleSpinC.c
    ICONS       icons/ObcExampleSpinC.svg)
set_target_properties(ObcExampleSpinC PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
