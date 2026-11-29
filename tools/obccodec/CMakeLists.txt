# The library target is called obccodec too, so the tool target has another
# name; the binary is build/tools/obccodec/obccodec.
add_executable(obccodec-tool main.cpp)
set_target_properties(obccodec-tool PROPERTIES OUTPUT_NAME obccodec)
target_link_libraries(obccodec-tool PRIVATE obccodec obccodecgui Qt6::Core Qt6::Gui)
target_compile_options(obccodec-tool PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
