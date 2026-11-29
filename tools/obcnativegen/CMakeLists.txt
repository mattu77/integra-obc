# obcnativegen: the synthetic benchmark scenes NB-2 / NB-3 (specs/native/performance.md NF§5.1).
add_executable(obcnativegen main.cpp)
target_link_libraries(obcnativegen PRIVATE obcnativetesting Qt6::Gui)
target_compile_options(obcnativegen PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
