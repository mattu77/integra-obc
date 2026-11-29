# The 6100 traffic of the video output benchmark (specs/output/testing.md OX§5.5).
add_executable(obcoutbench main.cpp)
target_link_libraries(obcoutbench PRIVATE Qt6::Core $<$<PLATFORM_ID:Windows>:ws2_32>)
target_compile_options(obcoutbench PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
