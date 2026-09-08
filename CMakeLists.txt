cmake_minimum_required(VERSION 3.15)
project(chronosynth_minimal LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# -------------------------------------------------------------------
# Ensure Z3 is found from the pre-built location (no source build)
# -------------------------------------------------------------------
set(Z3_DIR "/home/msi/Combination/mockturtle-master/chronosynth_minimal/_deps/z3-build"
    CACHE PATH "Path to Z3 build tree containing Z3Config.cmake" FORCE)
find_package(Z3 REQUIRED)

# Define missing variables used later
set(MOCKTURTLE_ROOT "/home/msi/Combination/mockturtle-master")
set(MOCKTURTLE_INCLUDE_DIR ${MOCKTURTLE_ROOT}/include)
set(KITTY_INCLUDE_DIR ${MOCKTURTLE_ROOT}/lib/kitty)

# Optional: MLIR for dialect generation (Task 16)
option(CHRONOSYNTH_USE_MLIR "Enable MLIR dialect generation" OFF)
if(CHRONOSYNTH_USE_MLIR)
    find_package(LLVM REQUIRED CONFIG)
    find_package(MLIR REQUIRED CONFIG)

    # Map LLVM components to library names
    llvm_map_components_to_libnames(LLVM_LIBS support core irreader)

    # Define MLIR libraries needed by chronosynth
    set(MLIR_LIBS
        MLIRIR
        MLIRPass
        MLIRFuncDialect
        MLIRSupport
        MLIRDialect
        MLIRAnalysis
        MLIRTransforms
        MLIRParser
    )

    # Add include directories for MLIR and LLVM
    include_directories(${LLVM_INCLUDE_DIRS} ${MLIR_INCLUDE_DIRS})
endif()

# Paths to mockturtle and its dependencies
set(MOCKTURTLE_INCLUDE ${MOCKTURTLE_ROOT}/include)
set(MOCKTURTLE_LIB ${MOCKTURTLE_ROOT}/lib)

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

# Global include directories
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${MOCKTURTLE_INCLUDE}
    ${MOCKTURTLE_DEP_INCLUDES}
)

# Link directories
link_directories(${MOCKTURTLE_ROOT}/build)
if(CHRONOSYNTH_USE_MLIR)
    link_directories(${LLVM_LIBRARY_DIRS} ${MLIR_LIBRARY_DIRS})
endif()

# -------------------------------------------------------------------
# Provide nlohmann_json target (bundled header-only library)
# -------------------------------------------------------------------
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE ${MOCKTURTLE_LIB}/json)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)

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

# ---------- Task 8: ControlHardware HAL ----------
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

# ---------- Task 11: RTL‑aware XAG optimizer ----------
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

# Python bindings for XAG analysis (using conda pybind11)
set(pybind11_DIR "/home/msi/anaconda3/envs/tweedle_build/share/cmake/pybind11")
find_package(pybind11 CONFIG REQUIRED)
pybind11_add_module(chronosynth_xag src/xag/pybind_xag.cpp)
target_compile_definitions(chronosynth_xag PRIVATE FMT_HEADER_ONLY)
target_link_libraries(chronosynth_xag PRIVATE chronosynth_xag_ff chronosynth_xag_opt)
target_include_directories(chronosynth_xag PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
set_target_properties(chronosynth_xag PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Task 12: Path compression test
add_executable(test_path_compression tests/unit/cpp/xag/test_path_compression.cpp)
target_link_libraries(test_path_compression chronosynth_xag_opt)
target_include_directories(test_path_compression PRIVATE include)

# Task 13: Congestion model test
add_executable(test_congestion_model tests/unit/cpp/xag/test_congestion_model.cpp)
target_link_libraries(test_congestion_model chronosynth_xag_opt)
target_include_directories(test_congestion_model PRIVATE include)

# Task 14: Control‑Annotated IR exporter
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

# ---------- MLIR-related targets (Tasks 16,17,18) ----------
if(CHRONOSYNTH_USE_MLIR)
    # 16: TableGen generation (if AddMLIR available)
    if(COMMAND mlir_tablegen)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/include/chronosynth/Dialect)
        set(LLVM_TARGET_DEFINITIONS ${CMAKE_CURRENT_SOURCE_DIR}/include/chronosynth/Dialect/ChronoDialect.td)
        mlir_tablegen(ChronoDialect.h.inc -gen-dialect-decls)
        mlir_tablegen(ChronoDialect.cpp.inc -gen-dialect-defs)
        mlir_tablegen(ChronoOps.h.inc -gen-op-decls)
        mlir_tablegen(ChronoOps.cpp.inc -gen-op-defs)
        add_public_tablegen_target(ChronoDialectGen)
        include_directories(${CMAKE_CURRENT_BINARY_DIR}/include)
    endif()

    # 17 & 18: Dialect + TimingPreserver library (single library)
    add_library(chronosynth_dialect STATIC
        src/Dialect/ChronoDialect.cpp
        src/Dialect/ResourceValidation.cpp
        src/Transforms/TimingPreserver.cpp
    )
    target_include_directories(chronosynth_dialect PUBLIC include ${MLIR_INCLUDE_DIRS})
    target_link_libraries(chronosynth_dialect PUBLIC ${MLIR_LIBS} ${LLVM_LIBS})

    # Tests for Tasks 17 and 18 (require MLIR)
    add_executable(test_resource_validation tests/unit/cpp/test_resource_validation.cpp)
    target_include_directories(test_resource_validation PRIVATE include)
    target_link_libraries(test_resource_validation PRIVATE chronosynth_dialect)

    add_executable(test_timing_preserver tests/unit/cpp/test_timing_preserver.cpp)
    target_include_directories(test_timing_preserver PRIVATE include)
    target_link_libraries(test_timing_preserver PRIVATE chronosynth_dialect)

    # CRITICAL: MLIR is built without RTTI, so we must compile our MLIR-related code without RTTI
    set(MLIR_COMPILE_FLAGS "-fno-rtti")
    target_compile_options(chronosynth_dialect PRIVATE ${MLIR_COMPILE_FLAGS})
    target_compile_options(test_resource_validation PRIVATE ${MLIR_COMPILE_FLAGS})
    target_compile_options(test_timing_preserver PRIVATE ${MLIR_COMPILE_FLAGS})

    # Register MLIR tests
    add_test(NAME test_resource_validation COMMAND test_resource_validation)
    add_test(NAME test_timing_preserver COMMAND test_timing_preserver)
endif()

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
add_test(NAME test_path_compression COMMAND test_path_compression)
add_test(NAME test_congestion_model COMMAND test_congestion_model)
add_test(NAME test_transformation_acceptance COMMAND test_transformation_acceptance)

# End‑to‑end test for Tasks 10 & 11 (Grover)
add_test(NAME test_grover_chronosynth
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_grover_chronosynth.sh
         WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Task 14: Control‑Annotated IR unit test
add_executable(test_control_ir tests/unit/cpp/test_control_ir.cpp)
target_link_libraries(test_control_ir chronosynth_xag_opt chronosynth_xag_ff nlohmann_json::nlohmann_json)
target_include_directories(test_control_ir PRIVATE include)
add_test(NAME test_control_ir COMMAND test_control_ir)

# Task 16: Explicit test for ChronoDialect.td presence and content
add_executable(test_chrono_dialect tests/unit/cpp/test_chrono_dialect.cpp)
target_include_directories(test_chrono_dialect PRIVATE include)
add_test(NAME test_chrono_dialect COMMAND test_chrono_dialect)

# Ensure test_chrono_dialect can find ChronoDialect.td
target_compile_definitions(test_chrono_dialect PRIVATE PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# Task 19: Decoder model test
add_executable(test_decoder_model tests/unit/cpp/test_decoder_model.cpp)
target_include_directories(test_decoder_model PRIVATE include)
add_test(NAME test_decoder_model COMMAND test_decoder_model)

# Task 20: Z3-based scheduler
add_library(chronosynth_scheduler STATIC
    src/scheduling/scheduler.cpp
)
target_include_directories(chronosynth_scheduler PUBLIC include)
target_link_libraries(chronosynth_scheduler ${Z3_LIBRARIES})

# Unit test for scheduler
add_executable(test_scheduler tests/unit/cpp/test_scheduler.cpp)
target_link_libraries(test_scheduler chronosynth_scheduler ${Z3_LIBRARIES})
target_include_directories(test_scheduler PRIVATE include)
add_test(NAME test_scheduler COMMAND test_scheduler)

# Task 22: Greedy fallback scheduler (union‑find inspired)
add_library(chronosynth_greedy STATIC
    src/scheduling/greedy_scheduler.cpp
)
target_include_directories(chronosynth_greedy PUBLIC include)

add_executable(test_greedy_scheduler tests/unit/cpp/test_greedy_scheduler.cpp)
target_link_libraries(test_greedy_scheduler chronosynth_greedy)
target_include_directories(test_greedy_scheduler PRIVATE include)
add_test(NAME test_greedy_scheduler COMMAND test_greedy_scheduler)

# Task 23: Control IR generator
add_library(chronosynth_control STATIC
    src/control/control_ir_generator.cpp
)
target_include_directories(chronosynth_control PUBLIC include)
target_link_libraries(chronosynth_control nlohmann_json::nlohmann_json)

add_executable(test_control_ir_generator tests/unit/cpp/test_control_ir_generator.cpp)
target_link_libraries(test_control_ir_generator chronosynth_control)
target_include_directories(test_control_ir_generator PRIVATE include)
add_test(NAME test_control_ir_generator COMMAND test_control_ir_generator)
