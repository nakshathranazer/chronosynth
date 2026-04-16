cmake_minimum_required(VERSION 3.15)
project(chronosynth_minimal LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find required packages
find_package(nlohmann_json REQUIRED)
find_package(Z3 REQUIRED)

# Paths to mockturtle and its dependencies
set(MOCKTURTLE_ROOT "/home/msi/Combination/mockturtle-master")
set(MOCKTURTLE_INCLUDE ${MOCKTURTLE_ROOT}/include)
set(MOCKTURTLE_LIB ${MOCKTURTLE_ROOT}/lib)

# List of dependency include directories (from mockturtle's lib folder)
set(MOCKTURTLE_DEP_INCLUDES
    ${MOCKTURTLE_LIB}/kitty
    ${MOCKTURTLE_LIB}/parallel_hashmap
    ${MOCKTURTLE_LIB}/fmt
    ${MOCKTURTLE_LIB}/json
    ${MOCKTURTLE_LIB}/bill
    ${MOCKTURTLE_LIB}/percy
    ${MOCKTURTLE_LIB}/abcresub
    ${MOCKTURTLE_LIB}/eigen
    ${MOCKTURTLE_LIB}/lorina
    ${MOCKTURTLE_LIB}/sparsepp
    ${MOCKTURTLE_LIB}/rang
    ${MOCKTURTLE_LIB}/CLI11
    ${MOCKTURTLE_LIB}/glucose
    ${MOCKTURTLE_LIB}/tweedledum/include
)

# Global include directories (for all targets) – including project's own include/
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${MOCKTURTLE_INCLUDE}
    ${MOCKTURTLE_DEP_INCLUDES}
)

# Link directory (if any static library exists)
link_directories(${MOCKTURTLE_ROOT}/build)

# ---------- Task 2: QEC schedule parser ----------
add_executable(test_qec_schedule_parser
    tests/unit/cpp/test_qec_schedule_parser.cpp
    src/qec_schedule_parser.cpp
    src/phase0/qec_validator.cpp
)
target_link_libraries(test_qec_schedule_parser nlohmann_json::nlohmann_json)
target_compile_definitions(test_qec_schedule_parser PRIVATE PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ---------- Task 3: Timing budget ----------
add_executable(test_timing_budget
    tests/unit/cpp/test_timing_budget.cpp
    src/phase0/timing_budget.cpp
)

# ---------- Task 4: Continuous measurement ----------
add_executable(test_continuous_measurement
    tests/unit/cpp/test_continuous_measurement.cpp
    src/phase0/continuous_measurement.cpp
)

# ---------- Task 5: ChronolR stabilizer ----------
add_executable(test_chronolr_stabilizer
    tests/unit/cpp/test_chronolr_stabilizer.cpp
    src/phase0/chronolr_stabilizer.cpp
)

# ---------- Task 6: QEC validator ----------
add_executable(test_qec_validator
    tests/unit/cpp/test_qec_validator.cpp
    src/phase0/qec_validator.cpp
)
target_link_libraries(test_qec_validator nlohmann_json::nlohmann_json)

# ---------- Task 7: FPGA hardware model ----------
add_library(chronosynth_fpga_model STATIC src/hardware/fpga_model.cpp)
add_executable(test_fpga_model tests/unit/cpp/test_fpga_model.cpp)
target_link_libraries(test_fpga_model chronosynth_fpga_model)

# ---------- Task 8: ControlHardware HAL (header‑only) ----------
add_executable(test_control_hardware tests/unit/cpp/test_control_hardware.cpp)

# ---------- Task 9: Classical region detector ----------
add_library(chronosynth_analysis STATIC src/analysis/region_detector.cpp)
add_executable(test_region_detector tests/unit/cpp/test_region_detector.cpp)
target_link_libraries(test_region_detector chronosynth_analysis)

# ---------- Task 10: Feedforward detector ----------
add_library(chronosynth_xag_ff STATIC src/xag/feedforward_detector.cpp)
target_compile_options(chronosynth_xag_ff PRIVATE -fPIC)
add_executable(test_feedforward_detector tests/unit/cpp/xag/test_feedforward_detector.cpp)
target_link_libraries(test_feedforward_detector chronosynth_xag_ff)


# ---------- Task 11: RTL‑aware XAG optimizer (needs Z3 and mockturtle) ----------
   
add_library(chronosynth_xag_opt STATIC
    src/xag/rtl_optimizer.cpp
    src/xag/path_compression.cpp
    src/xag/congestion_model.cpp
    src/xag/control_ir.cpp
    src/xag/transformation_acceptance.cpp
)
target_compile_options(chronosynth_xag_opt PRIVATE -fPIC)
target_include_directories(chronosynth_xag_opt PUBLIC ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR} include)
target_link_libraries(chronosynth_xag_opt ${Z3_LIBRARIES})
# Disable Nauty (required by percy) – same as in mockturtle experiments
target_compile_definitions(chronosynth_xag_opt PRIVATE DISABLE_NAUTY)

add_executable(test_rtl_optimizer tests/unit/cpp/xag/test_rtl_optimizer.cpp)
target_link_libraries(test_rtl_optimizer chronosynth_xag_opt ${Z3_LIBRARIES})
target_include_directories(test_rtl_optimizer PRIVATE ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR} include)
target_compile_definitions(test_rtl_optimizer PRIVATE DISABLE_NAUTY)

# Task 10/11: Feedforward + RTL cost analyzer
add_executable(xag_analyzer src/xag/xag_analyzer.cpp)
target_compile_definitions(xag_analyzer PRIVATE FMT_HEADER_ONLY)
target_link_libraries(xag_analyzer chronosynth_xag_ff chronosynth_xag_opt nlohmann_json::nlohmann_json)
target_include_directories(xag_analyzer PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})


# Python bindings for XAG analysis (Option B)
set(pybind11_DIR "/home/msi/Combination/mockturtle-master/lib/tweedledum/external/pybind11/share/cmake/pybind11")
find_package(pybind11 CONFIG REQUIRED)
pybind11_add_module(chronosynth_xag src/xag/pybind_xag.cpp)
target_compile_definitions(chronosynth_xag PRIVATE FMT_HEADER_ONLY)
target_link_libraries(chronosynth_xag PRIVATE chronosynth_xag_ff chronosynth_xag_opt)
target_include_directories(chronosynth_xag PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
set_target_properties(chronosynth_xag PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
#add_dependencies(test_grover_chronosynth chronosynth_xag)



# Task 12: Path compression test
add_executable(test_path_compression tests/unit/cpp/xag/test_path_compression.cpp)
target_link_libraries(test_path_compression chronosynth_xag_opt)
target_include_directories(test_path_compression PRIVATE include)

#Task 13: 
add_executable(test_congestion_model tests/unit/cpp/xag/test_congestion_model.cpp)
target_link_libraries(test_congestion_model chronosynth_xag_opt)
target_include_directories(test_congestion_model PRIVATE include)


# Task 14: Control‑Annotated IR exporter

# Task 14: Control‑Annotated IR exporter (include feedforward source to resolve linking)
add_executable(control_ir_export 
    src/xag/control_ir_export.cpp
    src/xag/control_ir.cpp
    src/xag/transformation_acceptance.cpp
    src/xag/feedforward_detector.cpp
)
target_compile_definitions(control_ir_export PRIVATE FMT_HEADER_ONLY)
target_link_libraries(control_ir_export chronosynth_xag_opt nlohmann_json::nlohmann_json)
target_include_directories(control_ir_export PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
# Task 15: Transformation acceptance test
add_executable(test_transformation_acceptance tests/unit/cpp/xag/test_transformation_acceptance.cpp)
target_link_libraries(test_transformation_acceptance chronosynth_xag_opt)
target_include_directories(test_transformation_acceptance PRIVATE include)
# ---------- Register all tests ----------
enable_testing()
add_test(NAME test_qec_schedule_parser COMMAND test_qec_schedule_parser)
add_test(NAME test_timing_budget COMMAND test_timing_budget)
add_test(NAME test_continuous_measurement COMMAND test_continuous_measurement)
add_test(NAME test_chronolr_stabilizer COMMAND test_chronolr_stabilizer)
add_test(NAME test_qec_validator COMMAND test_qec_validator)
add_test(NAME test_fpga_model COMMAND test_fpga_model)
add_test(NAME test_control_hardware COMMAND test_control_hardware)
add_test(NAME test_region_detector COMMAND test_region_detector)
add_test(NAME test_feedforward_detector COMMAND test_feedforward_detector)
add_test(NAME test_rtl_optimizer COMMAND test_rtl_optimizer)

# End‑to‑end test for Tasks 10 & 11 (feedforward + RTL cost + Grover)
add_test(NAME test_grover_chronosynth
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_grover_chronosynth.sh
         WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME test_path_compression COMMAND test_path_compression)

add_test(NAME test_congestion_model COMMAND test_congestion_model)
add_test(NAME test_transformation_acceptance COMMAND test_transformation_acceptance)




