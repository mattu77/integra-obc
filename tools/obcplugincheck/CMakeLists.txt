# obc-plugin-check: the bundle checker of the plugin SDK (SKB§8), installed with OBC and the SDK.
add_executable(obc-plugin-check main.cpp)
target_link_libraries(obc-plugin-check PRIVATE obcrender Qt6::Gui)
target_compile_options(obc-plugin-check PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
install(TARGETS obc-plugin-check RUNTIME DESTINATION bin COMPONENT sdk)
