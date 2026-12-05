cmake_minimum_required(VERSION 3.14)
project(AggregateV3InstalledConsumer LANGUAGES CXX)

find_package(OmniSubOpAggregateV3 CONFIG REQUIRED)

add_executable(AggregateV3InstalledConsumer main.cpp)
target_compile_features(AggregateV3InstalledConsumer PRIVATE cxx_std_17)
target_link_libraries(AggregateV3InstalledConsumer PRIVATE
    OmniSubOpAggregateV3::omni_subop_aggregate_v3)
set_target_properties(AggregateV3InstalledConsumer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
