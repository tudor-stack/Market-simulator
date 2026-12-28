# Records the order flow of a simulation, the input of bench-replay
add_executable(flowgen flowgen/main.cpp)
target_link_libraries(flowgen PRIVATE si::api)
