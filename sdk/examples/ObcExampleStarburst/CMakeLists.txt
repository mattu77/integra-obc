# A pure geometry plugin built against the installed SDK (SKB§7).
cmake_minimum_required(VERSION 3.21)
project(ObcExampleStarburst LANGUAGES CXX)
find_package(OBCPluginSDK 1.0 REQUIRED)

obc_add_plugin(ObcExampleStarburst
    ID          org.integra.obc.example.starburst
    VERSION     1.0.0
    DESCRIPTION "Example geometry plugin: a starburst of rays"
    CLASSES     GEOMETRY:ObcExampleStarburst
    SOURCES     ObcExampleStarburst.cpp
    ICONS       icons/ObcExampleStarburst.svg)
