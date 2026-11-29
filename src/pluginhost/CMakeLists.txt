# --- obcpluginhost: the plugin host (specs/plugins/sdk/, SKM§3.1) -------------------
# Module discovery and loading, the class registry, instance records, the CORE
# and GPU stage interfaces, the fault guard and the stage composer. Qt Core and
# Gui (shader baking) only; the scene interfaces are provided by obcrender.
find_package(Qt6 REQUIRED COMPONENTS Core Gui GuiPrivate ShaderTools)
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
    find_package(Qt6 REQUIRED COMPONENTS ShaderToolsPrivate)
    set(OBC_SHADERTOOLS Qt6::ShaderToolsPrivate)
else()
    set(OBC_SHADERTOOLS Qt6::ShaderTools)
endif()

add_library(obcpluginhost STATIC
    HostTypes.h
    Descriptor.cpp
    InstanceRecord.cpp  InstanceRecord.h
    PluginHost.cpp      PluginHost.h
    FaultGuard.cpp      FaultGuard.h
    Scratch.cpp         Scratch.h
    StageComposer.cpp   StageComposer.h
    Conformance.cpp     Conformance.h
    Ticks.cpp           Ticks.h
)
target_include_directories(obcpluginhost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${PROJECT_SOURCE_DIR}/sdk/include)
target_link_libraries(obcpluginhost PUBLIC Qt6::Core Qt6::Gui Qt6::GuiPrivate PRIVATE ${OBC_SHADERTOOLS} ${CMAKE_DL_LIBS})
target_compile_definitions(obcpluginhost PRIVATE
    OBC_DEV_PLUGIN_DIR="${CMAKE_BINARY_DIR}/plugins" OBC_DEV_BUILD_DIR="${CMAKE_BINARY_DIR}")
# No contraction of floating-point expressions (SKM§3.1, SKB§2.2).
target_compile_options(obcpluginhost PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -ffp-contract=off>)
