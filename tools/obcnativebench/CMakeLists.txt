# The native view benchmark (specs/native/performance.md §5): build/tools/obcnativebench/obcnative-bench.
add_executable(obcnative-bench main.cpp)
target_link_libraries(obcnative-bench PRIVATE obcnativeview obcnativetesting Qt6::Widgets)
target_compile_definitions(obcnative-bench PRIVATE OBC_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_compile_options(obcnative-bench PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
