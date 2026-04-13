cmake_minimum_required(VERSION 3.15)
project(chronosynth_minimal LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Only need nlohmann_json (header-only) and Z3 (system)
find_package(nlohmann_json REQUIRED)

# Optionally find Z3 if you plan to add it later, but not needed for this test
# find_package(Z3 REQUIRED)

add_executable(test_qec_schedule_parser
    tests/unit/cpp/test_qec_schedule_parser.cpp
    src/qec_schedule_parser.cpp
    src/phase0/qec_validator.cpp
)
target_compile_definitions(test_qec_schedule_parser PRIVATE PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(test_qec_schedule_parser PRIVATE include)
target_link_libraries(test_qec_schedule_parser nlohmann_json::nlohmann_json)


add_executable(test_timing_budget
    tests/unit/cpp/test_timing_budget.cpp
    src/phase0/timing_budget.cpp
)

target_include_directories(test_timing_budget PRIVATE include)
# No extra libraries needed (only STL)
# Task 4: Continuous measurement round
add_executable(test_continuous_measurement
    tests/unit/cpp/test_continuous_measurement.cpp
    src/phase0/continuous_measurement.cpp
)
target_include_directories(test_continuous_measurement PRIVATE include)

# Task 5: ChronolR stabilizer extraction function
add_executable(test_chronolr_stabilizer
    tests/unit/cpp/test_chronolr_stabilizer.cpp
    src/phase0/chronolr_stabilizer.cpp
)
target_include_directories(test_chronolr_stabilizer PRIVATE include)
# Task 6: QEC spec validator
add_executable(test_qec_validator
    tests/unit/cpp/test_qec_validator.cpp
    src/phase0/qec_validator.cpp
)
target_include_directories(test_qec_validator PRIVATE include)
target_link_libraries(test_qec_validator nlohmann_json::nlohmann_json)

# Task 7: FPGA Hardware Model
add_library(chronosynth_fpga_model STATIC
    src/hardware/fpga_model.cpp
)
target_include_directories(chronosynth_fpga_model PUBLIC include)

add_executable(test_fpga_model
    tests/unit/cpp/test_fpga_model.cpp
)
target_link_libraries(test_fpga_model chronosynth_fpga_model)
target_include_directories(test_fpga_model PRIVATE include)
# Task 8: ControlHardware abstract class (HAL)
add_executable(test_control_hardware
    tests/unit/cpp/test_control_hardware.cpp
)
target_include_directories(test_control_hardware PRIVATE include)
# No linking required (pure header-only for the abstract class)
# Task 9: Classical region detector
add_library(chronosynth_analysis STATIC
    src/analysis/region_detector.cpp
)
target_include_directories(chronosynth_analysis PUBLIC include)

add_executable(test_region_detector
    tests/unit/cpp/test_region_detector.cpp
)
target_link_libraries(test_region_detector chronosynth_analysis)
target_include_directories(test_region_detector PRIVATE include)




enable_testing()
add_test(NAME test_qec_schedule_parser COMMAND test_qec_schedule_parser)

add_test(NAME test_timing_budget COMMAND test_timing_budget)
add_test(NAME test_continuous_measurement COMMAND test_continuous_measurement)
add_test(NAME test_chronolr_stabilizer COMMAND test_chronolr_stabilizer)

add_test(NAME test_qec_validator COMMAND test_qec_validator)

add_test(NAME test_fpga_model COMMAND test_fpga_model)
add_test(NAME test_control_hardware COMMAND test_control_hardware)
add_test(NAME test_region_detector COMMAND test_region_detector)

