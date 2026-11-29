# The VizScript benchmarks (specs/script/testing.md VT§6): build/tools/obcscriptbench/obcscriptbench.
add_executable(obcscriptbench main.cpp)
target_link_libraries(obcscriptbench PRIVATE obcnativetesting obcscript Qt6::Gui)
target_compile_definitions(obcscriptbench PRIVATE OBC_SPECS_DIR="${PROJECT_SOURCE_DIR}/specs")
target_compile_options(obcscriptbench PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
