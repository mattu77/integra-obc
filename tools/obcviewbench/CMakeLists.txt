# obc-view-latency: the view measurements of specs/native/split/view-transport.md SV§7
# (SA15) for the in-process view and the cross-process view (bench/view-latency.sh).
add_executable(obc-view-latency main.cpp)
target_link_libraries(obc-view-latency PRIVATE obcnativeview obcnativetesting obcviewclient Qt6::Widgets Qt6::Network)
target_compile_options(obc-view-latency PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_dependencies(obc-view-latency obc-renderer)
