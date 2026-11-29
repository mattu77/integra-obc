# An OBC plugin built against the installed SDK (specs/plugins/sdk/build.md SKB§7):
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=<sdk prefix> && cmake --build build
#   cmake --install build --component plugins --prefix <dir>   (bundle under <dir>/lib/obc/plugins)
cmake_minimum_required(VERSION 3.21)
project(ObcExampleSpin LANGUAGES CXX)
find_package(OBCPluginSDK 1.0 REQUIRED)

obc_add_plugin(ObcExampleSpin
    ID          org.integra.obc.example.spin
    VERSION     1.0.0
    DESCRIPTION "Example function plugin: rotates its container"
    CLASSES     CONTAINER_FUNCTION:ObcExampleSpin
    SOURCES     ObcExampleSpin.cpp
    ICONS       icons/ObcExampleSpin.svg)
