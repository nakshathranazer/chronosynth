cmake_minimum_required(VERSION 3.15)
project(chronosynth_minimal LANGUAGES CXX)
# -------------------------------------------------------------------
# Assert guard: this project's unit tests use <cassert>.  CMake's
# Release-family build types add -DNDEBUG, which compiles every
# assert() out and turns the test suite into a pile of no-ops that
# silently "pass".  Refuse to configure that way unless the caller
# explicitly opts in.
# -------------------------------------------------------------------
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CHRONOSYNTH_ALLOW_RELEASE_TESTS)
    message(FATAL_ERROR
        "Release builds strip asserts, disabling the unit-test suite. "
        "Use -DCMAKE_BUILD_TYPE=Debug (or set "
        "-DCHRONOSYNTH_ALLOW_RELEASE_TESTS=ON to opt in).")
endif()


set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

enable_testing()

# Z3 path with environment variable override
if(DEFINED ENV{Z3_DIR})
  set(Z3_DIR "$ENV{Z3_DIR}" CACHE PATH "Path to Z3 build tree")
else()
  set(Z3_DIR "/home/msi/Combination/mockturtle-master/chronosynth_minimal/_deps/z3-build" CACHE PATH "Path to Z3 build tree")
endif()
find_package(Z3 REQUIRED)

# Yosys is REQUIRED by Task 32 (synthesis regression check) and Task 34
# (formal equivalence).  Locate it once, here, so both tasks can use it.
if(NOT DEFINED YOSYS_BINARY OR YOSYS_BINARY STREQUAL "YOSYS_BINARY-NOTFOUND")
    find_program(YOSYS_BINARY NAMES yosys)
endif()
if(NOT YOSYS_BINARY)
    message(FATAL_ERROR
        "Yosys is REQUIRED for Tasks 32 & 34 but was not found on PATH.\n"
        "  * Install it (apt install yosys, or build from source), or\n"
        "  * Re-run cmake with -DYOSYS_BINARY=/absolute/path/to/yosys")
endif()
message(STATUS "Using Yosys at ${YOSYS_BINARY}")

# Mockturtle path with environment variable override
if(DEFINED ENV{MOCKTURTLE_ROOT})
  set(MOCKTURTLE_ROOT "$ENV{MOCKTURTLE_ROOT}" CACHE PATH "Root of mockturtle installation")
else()
  set(MOCKTURTLE_ROOT "/home/msi/Combination/mockturtle-master" CACHE PATH "Root of mockturtle installation")
endif()
set(MOCKTURTLE_INCLUDE_DIR ${MOCKTURTLE_ROOT}/include)
set(MOCKTURTLE_INCLUDE ${MOCKTURTLE_ROOT}/include)
set(KITTY_INCLUDE_DIR ${MOCKTURTLE_ROOT}/lib/kitty)

# MLIR option
option(CHRONOSYNTH_USE_MLIR "Enable MLIR dialect generation" OFF)
if(CHRONOSYNTH_USE_MLIR)
    find_package(LLVM REQUIRED CONFIG)
    find_package(MLIR REQUIRED CONFIG)
    llvm_map_components_to_libnames(LLVM_LIBS
    support
    core
    irreader
    asmparser
    passes
)
    set(MLIR_LIBS MLIRIR MLIRPass MLIRFuncDialect MLIRSupport MLIRDialect MLIRAnalysis MLIRTransforms MLIRParser)
    include_directories(${LLVM_INCLUDE_DIRS} ${MLIR_INCLUDE_DIRS})
endif()

# Dependency include directories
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
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include ${MOCKTURTLE_INCLUDE} ${MOCKTURTLE_DEP_INCLUDES})
link_directories(${MOCKTURTLE_ROOT}/build)
if(CHRONOSYNTH_USE_MLIR)
    link_directories(${LLVM_LIBRARY_DIRS} ${MLIR_LIBRARY_DIRS})
endif()

# nlohmann_json header-only target
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE ${MOCKTURTLE_LIB}/json)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)

# ---- Executables / Libraries ----

# Task 2
add_executable(test_qec_schedule_parser tests/unit/cpp/test_qec_schedule_parser.cpp src/qec_schedule_parser.cpp src/phase0/qec_validator.cpp)
target_link_libraries(test_qec_schedule_parser nlohmann_json::nlohmann_json)
target_compile_definitions(test_qec_schedule_parser PRIVATE PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# Task 3
add_executable(test_timing_budget tests/unit/cpp/test_timing_budget.cpp src/phase0/timing_budget.cpp)

# Task 4
add_executable(test_continuous_measurement tests/unit/cpp/test_continuous_measurement.cpp src/phase0/continuous_measurement.cpp src/phase0/chronolr_stabilizer.cpp)
target_link_libraries(test_continuous_measurement chronosynth_decoder_pipeline)

# Task 5
add_executable(test_chronolr_stabilizer tests/unit/cpp/test_chronolr_stabilizer.cpp src/phase0/chronolr_stabilizer.cpp)

# Task 6
add_executable(test_qec_validator tests/unit/cpp/test_qec_validator.cpp src/phase0/qec_validator.cpp)
target_link_libraries(test_qec_validator nlohmann_json::nlohmann_json)

# Task 7
add_library(chronosynth_fpga_model STATIC src/hardware/fpga_model.cpp)
add_executable(test_fpga_model tests/unit/cpp/test_fpga_model.cpp)
target_link_libraries(test_fpga_model chronosynth_fpga_model)

# Task 8
add_executable(test_control_hardware tests/unit/cpp/test_control_hardware.cpp)
target_link_libraries(test_control_hardware chronosynth_fpga_model)

# Task 9
add_library(chronosynth_analysis STATIC src/analysis/region_detector.cpp)
add_executable(test_region_detector tests/unit/cpp/test_region_detector.cpp)
target_link_libraries(test_region_detector chronosynth_analysis)

# Task 10
add_library(chronosynth_xag_ff STATIC src/xag/feedforward_detector.cpp)
target_compile_options(chronosynth_xag_ff PRIVATE -fPIC)
add_executable(test_feedforward_detector tests/unit/cpp/xag/test_feedforward_detector.cpp)
target_link_libraries(test_feedforward_detector chronosynth_xag_ff)

# Task 11
add_library(chronosynth_xag_opt STATIC src/xag/rtl_optimizer.cpp src/xag/path_compression.cpp src/xag/congestion_model.cpp src/xag/control_ir.cpp src/xag/transformation_acceptance.cpp)
target_compile_options(chronosynth_xag_opt PRIVATE -fPIC)
target_include_directories(chronosynth_xag_opt PUBLIC ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR} include)
target_link_libraries(chronosynth_xag_opt ${Z3_LIBRARIES})
target_compile_definitions(chronosynth_xag_opt PRIVATE DISABLE_NAUTY)

add_executable(test_rtl_optimizer tests/unit/cpp/xag/test_rtl_optimizer.cpp)
target_link_libraries(test_rtl_optimizer chronosynth_xag_opt ${Z3_LIBRARIES})
target_include_directories(test_rtl_optimizer PRIVATE ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR} include)
target_compile_definitions(test_rtl_optimizer PRIVATE DISABLE_NAUTY)

# Task 10/11 analyzer
add_executable(xag_analyzer src/xag/xag_analyzer.cpp)
target_compile_definitions(xag_analyzer PRIVATE FMT_HEADER_ONLY)
target_link_libraries(xag_analyzer chronosynth_xag_ff chronosynth_xag_opt nlohmann_json::nlohmann_json)
target_include_directories(xag_analyzer PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})

# Python bindings
if(DEFINED ENV{pybind11_DIR})
  set(pybind11_DIR "$ENV{pybind11_DIR}" CACHE PATH "pybind11 config dir")
else()
  set(pybind11_DIR "/home/msi/anaconda3/envs/tweedle_build/share/cmake/pybind11" CACHE PATH "pybind11 config dir")
endif()
find_package(pybind11 CONFIG REQUIRED)
pybind11_add_module(chronosynth_xag src/xag/pybind_xag.cpp)
target_compile_definitions(chronosynth_xag PRIVATE FMT_HEADER_ONLY)
target_link_libraries(chronosynth_xag PRIVATE chronosynth_xag_ff chronosynth_xag_opt)
target_include_directories(chronosynth_xag PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
set_target_properties(chronosynth_xag PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Task 12: path compression depth test
add_executable(test_path_compression tests/unit/cpp/xag/test_path_compression.cpp)
target_link_libraries(test_path_compression chronosynth_xag_opt)
target_include_directories(test_path_compression PRIVATE include)

# NEW: path compression correctness test
add_executable(test_path_compression_correctness tests/unit/cpp/xag/test_path_compression_correctness.cpp)
target_link_libraries(test_path_compression_correctness chronosynth_xag_opt)
target_include_directories(test_path_compression_correctness PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})

# Task 13
add_executable(test_congestion_model tests/unit/cpp/xag/test_congestion_model.cpp)
target_link_libraries(test_congestion_model chronosynth_xag_opt)
target_include_directories(test_congestion_model PRIVATE include)

# Task 14
add_executable(control_ir_export src/xag/control_ir_export.cpp src/xag/control_ir.cpp src/xag/transformation_acceptance.cpp src/xag/feedforward_detector.cpp)
target_compile_definitions(control_ir_export PRIVATE FMT_HEADER_ONLY)
target_link_libraries(control_ir_export chronosynth_xag_opt nlohmann_json::nlohmann_json)
target_include_directories(control_ir_export PRIVATE include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})

# Task 15
add_executable(test_transformation_acceptance tests/unit/cpp/xag/test_transformation_acceptance.cpp)
target_link_libraries(test_transformation_acceptance chronosynth_xag_opt)
target_include_directories(test_transformation_acceptance PRIVATE include)

# Register non-MLIR tests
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
add_test(NAME test_path_compression_correctness COMMAND test_path_compression_correctness)
add_test(NAME test_congestion_model COMMAND test_congestion_model)
add_test(NAME test_transformation_acceptance COMMAND test_transformation_acceptance)

add_test(NAME test_grover_chronosynth COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_grover_chronosynth.sh WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

add_executable(test_control_ir tests/unit/cpp/test_control_ir.cpp)
target_link_libraries(test_control_ir chronosynth_xag_opt chronosynth_xag_ff nlohmann_json::nlohmann_json)
target_include_directories(test_control_ir PRIVATE include)
add_test(NAME test_control_ir COMMAND test_control_ir)

add_executable(test_chrono_dialect tests/unit/cpp/test_chrono_dialect.cpp)
target_include_directories(test_chrono_dialect PRIVATE include)
add_test(NAME test_chrono_dialect COMMAND test_chrono_dialect)
target_compile_definitions(test_chrono_dialect PRIVATE PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_decoder_model tests/unit/cpp/test_decoder_model.cpp)
target_include_directories(test_decoder_model PRIVATE include)
target_link_libraries(test_decoder_model PRIVATE chronosynth_decoder_pipeline)
add_test(NAME test_decoder_model COMMAND test_decoder_model)

add_library(chronosynth_scheduler STATIC src/scheduling/scheduler.cpp)
target_include_directories(chronosynth_scheduler PUBLIC include)
target_link_libraries(chronosynth_scheduler ${Z3_LIBRARIES})

add_executable(test_scheduler tests/unit/cpp/test_scheduler.cpp)
target_link_libraries(test_scheduler chronosynth_scheduler ${Z3_LIBRARIES})
target_include_directories(test_scheduler PRIVATE include)
add_test(NAME test_scheduler COMMAND test_scheduler)

add_library(chronosynth_greedy STATIC src/scheduling/greedy_scheduler.cpp)
target_include_directories(chronosynth_greedy PUBLIC include)

add_executable(test_greedy_scheduler tests/unit/cpp/test_greedy_scheduler.cpp)
target_link_libraries(test_greedy_scheduler chronosynth_greedy)
target_include_directories(test_greedy_scheduler PRIVATE include)
add_test(NAME test_greedy_scheduler COMMAND test_greedy_scheduler)

add_library(chronosynth_control STATIC src/control/control_ir_generator.cpp)
target_include_directories(chronosynth_control PUBLIC include)
# control_ir_generator.cpp constructs a DecoderModel (FEEDBACK case),
# whose default member initializers call into decoder_model.cpp.  Those
# accessors are compiled into chronosynth_decoder_pipeline.
target_link_libraries(chronosynth_control PUBLIC
    chronosynth_decoder_pipeline
    nlohmann_json::nlohmann_json
)

# ---------- Task 41: LLVM backend ----------
add_library(chronosynth_llvm_backend STATIC
    src/backend/llvm_backend.cpp
)
target_include_directories(chronosynth_llvm_backend PUBLIC include)
target_link_libraries(chronosynth_llvm_backend PUBLIC
    chronosynth_control
    nlohmann_json::nlohmann_json
)

add_executable(test_control_ir_generator tests/unit/cpp/test_control_ir_generator.cpp)
target_link_libraries(test_control_ir_generator chronosynth_control)
target_include_directories(test_control_ir_generator PRIVATE include)
add_test(NAME test_control_ir_generator COMMAND test_control_ir_generator)

# ---------------------------------------------------------------------
# Everything below depends on the MLIR dialect / conversion libraries,
# which are only built when CHRONOSYNTH_USE_MLIR is ON. These targets
# (test_resource_validation, test_timing_preserver, test_mlir_to_xag,
# test_end_to_end_pipeline, and the chrono-dialect unit tests below)
# previously referenced
# chronosynth_dialect / chronosynth_conversion unconditionally, which
# would break `cmake configure` with CHRONOSYNTH_USE_MLIR=OFF. They are
# now all inside this guard, matching the option's actual purpose.
# ---------------------------------------------------------------------
if(CHRONOSYNTH_USE_MLIR)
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

    add_library(chronosynth_dialect STATIC src/Dialect/ChronoDialect.cpp src/Dialect/ResourceValidation.cpp src/Transforms/TimingPreserver.cpp)
    target_include_directories(chronosynth_dialect PUBLIC include ${MLIR_INCLUDE_DIRS})
    target_link_libraries(chronosynth_dialect PUBLIC ${MLIR_LIBS} ${LLVM_LIBS} chronosynth_fpga_model)

    add_executable(test_resource_validation tests/unit/cpp/test_resource_validation.cpp)
    target_include_directories(test_resource_validation PRIVATE include)
    target_link_libraries(test_resource_validation PRIVATE chronosynth_dialect)

    add_executable(test_timing_preserver tests/unit/cpp/test_timing_preserver.cpp)
    target_include_directories(test_timing_preserver PRIVATE include)
    target_link_libraries(test_timing_preserver PRIVATE chronosynth_dialect)

    set(MLIR_COMPILE_FLAGS "-fno-rtti")
    target_compile_options(chronosynth_dialect PRIVATE ${MLIR_COMPILE_FLAGS})
    target_compile_options(test_resource_validation PRIVATE ${MLIR_COMPILE_FLAGS})
    target_compile_options(test_timing_preserver PRIVATE ${MLIR_COMPILE_FLAGS})

    add_test(NAME test_resource_validation COMMAND test_resource_validation)
    add_test(NAME test_timing_preserver COMMAND test_timing_preserver)

    # MLIR-to-XAG conversion library
    add_library(chronosynth_conversion STATIC
        src/Conversion/MLIRToXAG.cpp
    )
    target_include_directories(chronosynth_conversion PUBLIC include ${MLIR_INCLUDE_DIRS} ${MOCKTURTLE_INCLUDE_DIR})
    target_link_libraries(chronosynth_conversion PUBLIC chronosynth_dialect chronosynth_xag_opt)
    target_compile_options(chronosynth_conversion PRIVATE -fno-rtti)

    add_executable(test_mlir_to_xag tests/unit/cpp/test_mlir_to_xag.cpp)
    target_compile_options(test_mlir_to_xag PRIVATE -fno-rtti)
    target_link_libraries(test_mlir_to_xag PRIVATE chronosynth_conversion)
    target_link_libraries(test_mlir_to_xag PRIVATE MLIRArithDialect)
    target_include_directories(test_mlir_to_xag PRIVATE include)
    add_test(NAME test_mlir_to_xag COMMAND test_mlir_to_xag)

    # End-to-end pipeline integration test: Verilog -> XAG -> auto-generated
    # MLIR -> passes -> lowered XAG (equivalence-checked against the
    # ORIGINAL XAG) -> schedule derived from MLIR attributes/use-def chain
    # -> Control IR. (tests/unit/cpp/test_end_to_end_pipeline.cpp now holds
    # this content; there is only one file in tests/unit/cpp for this test,
    # so there is only one target/one add_test below.)
    add_executable(test_end_to_end_pipeline
        tests/unit/cpp/test_end_to_end_pipeline.cpp
        src/phase0/qec_validator.cpp
        src/phase0/timing_budget.cpp
    )
    target_include_directories(test_end_to_end_pipeline PRIVATE
        include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
    target_link_libraries(test_end_to_end_pipeline
        chronosynth_xag_ff
        chronosynth_xag_opt
        chronosynth_scheduler
        chronosynth_greedy
        chronosynth_control
        chronosynth_fpga_model
        chronosynth_dialect
        chronosynth_conversion
        MLIRArithDialect
        nlohmann_json::nlohmann_json
        ${Z3_LIBRARIES}
    )
    target_compile_options(test_end_to_end_pipeline PRIVATE -fno-rtti)
    target_compile_definitions(test_end_to_end_pipeline PRIVATE
        FMT_HEADER_ONLY
        PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        SCRIPT_DIR_ENV_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME test_end_to_end_pipeline COMMAND test_end_to_end_pipeline
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # Test that unsupported chrono ops are rejected
    add_executable(test_chrono_unsupported_lowering tests/unit/cpp/test_chrono_unsupported_lowering.cpp)
    target_compile_options(test_chrono_unsupported_lowering PRIVATE -fno-rtti)
    target_link_libraries(test_chrono_unsupported_lowering PRIVATE chronosynth_conversion)
    target_include_directories(test_chrono_unsupported_lowering PRIVATE include)
    add_test(NAME test_chrono_unsupported_lowering COMMAND test_chrono_unsupported_lowering)
    
    # Focused end-to-end trace of chrono.send -> Control IR -> LLVM IR.
    add_executable(test_chrono_send_e2e
        tests/unit/cpp/test_chrono_send_e2e.cpp
    )
    target_include_directories(test_chrono_send_e2e PRIVATE
        include
        ${MOCKTURTLE_INCLUDE_DIR}
    )
    target_link_libraries(test_chrono_send_e2e PRIVATE
        chronosynth_dialect
        chronosynth_scheduler
        chronosynth_greedy
        chronosynth_control
        chronosynth_llvm_backend
        MLIRArithDialect
        nlohmann_json::nlohmann_json
        ${Z3_LIBRARIES}
    )
    target_compile_options(test_chrono_send_e2e PRIVATE -fno-rtti)
    target_compile_definitions(test_chrono_send_e2e PRIVATE
        FMT_HEADER_ONLY
        PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME test_chrono_send_e2e COMMAND test_chrono_send_e2e
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # Stage-level profiling of chrono.send -> Control IR -> LLVM IR.
    # This is a separate executable; the original end-to-end test is unchanged.
    add_executable(test_chrono_send_profile
        tests/unit/cpp/test_chrono_send_profile.cpp
    )
    target_include_directories(test_chrono_send_profile PRIVATE
        include
        ${MOCKTURTLE_INCLUDE_DIR}
    )
    target_link_libraries(test_chrono_send_profile PRIVATE
        chronosynth_dialect
        chronosynth_scheduler
        chronosynth_greedy
        chronosynth_control
        chronosynth_llvm_backend
        MLIRArithDialect
        nlohmann_json::nlohmann_json
        ${Z3_LIBRARIES}
    )
    target_compile_options(test_chrono_send_profile PRIVATE -fno-rtti)
    target_compile_definitions(test_chrono_send_profile PRIVATE
        FMT_HEADER_ONLY
        PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME test_chrono_send_profile COMMAND test_chrono_send_profile
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # Test dialect registration
    add_executable(test_dialect_registration tests/unit/cpp/test_dialect_registration.cpp)
    target_link_libraries(test_dialect_registration PRIVATE chronosynth_dialect MLIRIR)
    target_include_directories(test_dialect_registration PRIVATE include)
    target_compile_options(test_dialect_registration PRIVATE -fno-rtti)
    add_test(NAME test_dialect_registration COMMAND test_dialect_registration)

    add_executable(test_chrono_op_verification tests/unit/cpp/test_chrono_op_verification.cpp)
    target_link_libraries(test_chrono_op_verification PRIVATE chronosynth_dialect MLIRIR MLIRArithDialect)
    add_test(NAME test_chrono_op_verification COMMAND test_chrono_op_verification)
endif()

# ---------- Task 24: Multi-FPGA model ----------
add_library(chronosynth_multifpga STATIC
    src/multifpga/inter_fpga_link.cpp
    src/multifpga/multi_fpga_system.cpp
)
target_include_directories(chronosynth_multifpga PUBLIC include)
target_link_libraries(chronosynth_multifpga PUBLIC chronosynth_scheduler)

add_executable(test_inter_fpga_link tests/unit/cpp/multifpga/test_inter_fpga_link.cpp)
target_link_libraries(test_inter_fpga_link PRIVATE chronosynth_multifpga)
target_include_directories(test_inter_fpga_link PRIVATE include)
add_test(NAME test_inter_fpga_link COMMAND test_inter_fpga_link)

add_executable(test_multi_fpga_system tests/unit/cpp/multifpga/test_multi_fpga_system.cpp)
target_link_libraries(test_multi_fpga_system PRIVATE chronosynth_multifpga chronosynth_scheduler ${Z3_LIBRARIES})
target_include_directories(test_multi_fpga_system PRIVATE include)
add_test(NAME test_multi_fpga_system COMMAND test_multi_fpga_system)

# ---------- Task 25: cross-FPGA merge protocol ----------
add_library(chronosynth_merge_protocol STATIC
    src/multifpga/merge_protocol.cpp
)
target_include_directories(chronosynth_merge_protocol PUBLIC include)
target_link_libraries(chronosynth_merge_protocol PUBLIC chronosynth_multifpga chronosynth_scheduler)

add_executable(test_merge_protocol
    tests/unit/cpp/multifpga/test_merge_protocol.cpp
)
target_include_directories(test_merge_protocol PRIVATE include)
target_link_libraries(test_merge_protocol PRIVATE
    chronosynth_merge_protocol
    chronosynth_multifpga
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
add_test(NAME test_merge_protocol COMMAND test_merge_protocol)

# ---------- Task 26: streaming decoder pipeline ----------
add_library(chronosynth_decoder_pipeline STATIC
    src/hardware/decoder_pipeline.cpp
    src/hardware/decoder_model.cpp
)
target_include_directories(chronosynth_decoder_pipeline PUBLIC include)
target_link_libraries(chronosynth_decoder_pipeline PUBLIC nlohmann_json::nlohmann_json)

add_executable(test_decoder_pipeline tests/unit/cpp/hardware/test_decoder_pipeline.cpp)
target_include_directories(test_decoder_pipeline PRIVATE include)
target_link_libraries(test_decoder_pipeline PRIVATE chronosynth_decoder_pipeline chronosynth_scheduler)
add_test(NAME test_decoder_pipeline COMMAND test_decoder_pipeline)

# ---------- Task 27: union-find data structures (12-bit fixed point) ----------
add_library(chronosynth_decoder_types STATIC
    src/decoder/union_find_types.cpp
)
target_include_directories(chronosynth_decoder_types PUBLIC include)
target_link_libraries(chronosynth_decoder_types PUBLIC nlohmann_json::nlohmann_json)

add_executable(test_union_find_types tests/unit/cpp/decoder/test_union_find_types.cpp)
target_include_directories(test_union_find_types PRIVATE include)
target_link_libraries(test_union_find_types PRIVATE chronosynth_decoder_types)
add_test(NAME test_union_find_types COMMAND test_union_find_types)

# ---------- Task 28: bounded union-find + decoder-choice documentation ----------
add_library(chronosynth_decoder_doc STATIC
    src/decoder/bounded_union_find.cpp
    src/decoder/decoder_choice_doc.cpp
)
target_include_directories(chronosynth_decoder_doc PUBLIC include)
target_link_libraries(chronosynth_decoder_doc PUBLIC
    chronosynth_decoder_types
    nlohmann_json::nlohmann_json
)

add_executable(test_bounded_union_find tests/unit/cpp/decoder/test_bounded_union_find.cpp)
target_include_directories(test_bounded_union_find PRIVATE include)
target_link_libraries(test_bounded_union_find PRIVATE chronosynth_decoder_doc)
add_test(NAME test_bounded_union_find COMMAND test_bounded_union_find)

add_executable(test_decoder_choice_doc tests/unit/cpp/decoder/test_decoder_choice_doc.cpp)
target_include_directories(test_decoder_choice_doc PRIVATE include)
target_link_libraries(test_decoder_choice_doc PRIVATE
    chronosynth_decoder_doc
    chronosynth_decoder_pipeline
)
add_test(NAME test_decoder_choice_doc COMMAND test_decoder_choice_doc)

# ---------- Task 29: pipeline extractor with Leiserson-Saxe retiming ----------
add_library(chronosynth_pipeline_extractor STATIC
    src/control/pipeline_extractor.cpp
)
target_include_directories(chronosynth_pipeline_extractor PUBLIC include)
target_link_libraries(chronosynth_pipeline_extractor PUBLIC
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_pipeline_extractor
    tests/unit/cpp/control/test_pipeline_extractor.cpp
)
target_include_directories(test_pipeline_extractor PRIVATE include)
target_link_libraries(test_pipeline_extractor PRIVATE
    chronosynth_pipeline_extractor
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
add_test(NAME test_pipeline_extractor COMMAND test_pipeline_extractor)

# ---------- Task 30: pipeline hazard detector ----------
add_library(chronosynth_hazard_detector STATIC
    src/control/hazard_detector.cpp
)
target_include_directories(chronosynth_hazard_detector PUBLIC include)
target_link_libraries(chronosynth_hazard_detector PUBLIC
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_hazard_detector
    tests/unit/cpp/control/test_hazard_detector.cpp
)
target_include_directories(test_hazard_detector PRIVATE include)
target_link_libraries(test_hazard_detector PRIVATE
    chronosynth_hazard_detector
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
add_test(NAME test_hazard_detector COMMAND test_hazard_detector)

# ---------- Task 31: physical-aware scheduling ----------
add_library(chronosynth_physical STATIC
    src/physical/physical_scheduler.cpp
)
target_include_directories(chronosynth_physical PUBLIC include)
target_link_libraries(chronosynth_physical PUBLIC
    chronosynth_fpga_model
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_physical_scheduler
    tests/unit/cpp/physical/test_physical_scheduler.cpp
)
target_include_directories(test_physical_scheduler PRIVATE include)
target_link_libraries(test_physical_scheduler PRIVATE
    chronosynth_physical
    chronosynth_fpga_model
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
add_test(NAME test_physical_scheduler COMMAND test_physical_scheduler)

# ---------- Task 32: advanced RTL generator ----------
add_library(chronosynth_rtl STATIC
    src/rtl/rtl_generator.cpp
)
target_include_directories(chronosynth_rtl PUBLIC include)
target_link_libraries(chronosynth_rtl PUBLIC
    chronosynth_hazard_detector
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_rtl_generator
    tests/unit/cpp/rtl/test_rtl_generator.cpp
)
target_include_directories(test_rtl_generator PRIVATE include)
target_link_libraries(test_rtl_generator PRIVATE
    chronosynth_rtl
    chronosynth_hazard_detector
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
# Task 32 also runs the emitted SV through Yosys as a regression check.
target_compile_definitions(test_rtl_generator PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_rtl_generator COMMAND test_rtl_generator)

# ---------- Task 33: automated timing closure ----------
add_library(chronosynth_timing_closure STATIC
    src/timing/timing_closure.cpp
)
target_include_directories(chronosynth_timing_closure PUBLIC include)
target_link_libraries(chronosynth_timing_closure PUBLIC
    chronosynth_scheduler
    chronosynth_pipeline_extractor
    nlohmann_json::nlohmann_json
)

add_executable(test_timing_closure
    tests/unit/cpp/timing/test_timing_closure.cpp
)
target_include_directories(test_timing_closure PRIVATE include)
target_link_libraries(test_timing_closure PRIVATE
    chronosynth_timing_closure
    chronosynth_scheduler
    chronosynth_pipeline_extractor
    ${Z3_LIBRARIES}
)
add_test(NAME test_timing_closure COMMAND test_timing_closure)

# ---------- Task 34: formal verification (Yosys REQUIRED) ----------
add_library(chronosynth_verification STATIC
    src/verification/formal_verification.cpp
)
target_include_directories(chronosynth_verification PUBLIC include)
target_link_libraries(chronosynth_verification PUBLIC
    chronosynth_scheduler
    chronosynth_hazard_detector
    nlohmann_json::nlohmann_json
)

add_executable(test_formal_verification
    tests/unit/cpp/verification/test_formal_verification.cpp
)
target_include_directories(test_formal_verification PRIVATE include)
target_link_libraries(test_formal_verification PRIVATE
    chronosynth_verification
    chronosynth_scheduler
    chronosynth_hazard_detector
    ${Z3_LIBRARIES}
)
target_compile_definitions(test_formal_verification PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_formal_verification COMMAND test_formal_verification)

# ---------- Task 35: resource arbitration with channel_busy bitmask ----------
add_library(chronosynth_arbitration STATIC
    src/arbitration/channel_busy.cpp
)
target_include_directories(chronosynth_arbitration PUBLIC include)
target_link_libraries(chronosynth_arbitration PUBLIC
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_channel_busy
    tests/unit/cpp/arbitration/test_channel_busy.cpp
)
target_include_directories(test_channel_busy PRIVATE include)
target_link_libraries(test_channel_busy PRIVATE
    chronosynth_arbitration
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
# Runs the emitted SV through Yosys as a synthesis regression check.
target_compile_definitions(test_channel_busy PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_channel_busy COMMAND test_channel_busy)

# ---------- Task 36: measurement events as asynchronous interrupts ----------
add_library(chronosynth_measurement STATIC
    src/measurement/meas_fifo.cpp
)
target_include_directories(chronosynth_measurement PUBLIC include)
target_link_libraries(chronosynth_measurement PUBLIC
    nlohmann_json::nlohmann_json
)

add_executable(test_meas_fifo
    tests/unit/cpp/measurement/test_meas_fifo.cpp
)
target_include_directories(test_meas_fifo PRIVATE include)
target_link_libraries(test_meas_fifo PRIVATE
    chronosynth_measurement
    ${Z3_LIBRARIES}
)
# Runs the emitted meas_fifo + meas_isr SV through Yosys as a
# synthesis regression check.
target_compile_definitions(test_meas_fifo PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_meas_fifo COMMAND test_meas_fifo)

# ---------- Task 37: power management (DVFS) ----------
add_library(chronosynth_power STATIC
    src/power/pmu.cpp
)
target_include_directories(chronosynth_power PUBLIC include)
target_link_libraries(chronosynth_power PUBLIC
    nlohmann_json::nlohmann_json
)

add_executable(test_pmu
    tests/unit/cpp/power/test_pmu.cpp
)
target_include_directories(test_pmu PRIVATE include)
target_link_libraries(test_pmu PRIVATE
    chronosynth_power
    ${Z3_LIBRARIES}
)
# Runs the emitted PMU SV through Yosys as a synthesis regression check.
target_compile_definitions(test_pmu PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_pmu COMMAND test_pmu)

# ---------- Task 38: jitter + alignment constraint enforcement ----------
add_library(chronosynth_pulse_constraints STATIC
    src/timing/pulse_constraints.cpp
)
target_include_directories(chronosynth_pulse_constraints PUBLIC include)
target_link_libraries(chronosynth_pulse_constraints PUBLIC
    chronosynth_scheduler
    nlohmann_json::nlohmann_json
)

add_executable(test_pulse_constraints
    tests/unit/cpp/timing/test_pulse_constraints.cpp
)
target_include_directories(test_pulse_constraints PRIVATE include)
target_link_libraries(test_pulse_constraints PRIVATE
    chronosynth_pulse_constraints
    chronosynth_scheduler
    ${Z3_LIBRARIES}
)
# Runs the emitted monitor SV through Yosys as a synthesis regression check.
target_compile_definitions(test_pulse_constraints PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_pulse_constraints COMMAND test_pulse_constraints)

# ---------- Full end-to-end integration test (all project claims) ----------
add_executable(test_chronosynth_e2e_full
    tests/unit/cpp/test_chronosynth_e2e_full.cpp
    src/phase0/qec_validator.cpp
    src/phase0/timing_budget.cpp
    src/qec_schedule_parser.cpp
)
target_include_directories(test_chronosynth_e2e_full PRIVATE
    include ${MOCKTURTLE_INCLUDE_DIR} ${KITTY_INCLUDE_DIR})
target_link_libraries(test_chronosynth_e2e_full PRIVATE
    chronosynth_scheduler
    chronosynth_greedy
    chronosynth_xag_opt
    chronosynth_xag_ff
    chronosynth_control
    chronosynth_fpga_model
    chronosynth_decoder_pipeline
    chronosynth_decoder_types
    chronosynth_decoder_doc
    chronosynth_multifpga
    chronosynth_merge_protocol
    nlohmann_json::nlohmann_json
    ${Z3_LIBRARIES}
)
target_compile_definitions(test_chronosynth_e2e_full PRIVATE
    FMT_HEADER_ONLY
    PROJECT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
if(CHRONOSYNTH_USE_MLIR)
    target_link_libraries(test_chronosynth_e2e_full PRIVATE
        chronosynth_dialect
        chronosynth_conversion
        MLIRArithDialect
    )
    target_compile_options(test_chronosynth_e2e_full PRIVATE -fno-rtti)
    target_compile_definitions(test_chronosynth_e2e_full PRIVATE
        CHRONOSYNTH_USE_MLIR)
endif()
add_test(NAME test_chronosynth_e2e_full COMMAND test_chronosynth_e2e_full
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# ---------- Task 39: FPGA backend ----------
add_library(chronosynth_backend STATIC
    src/backend/fpga_backend.cpp
)
target_include_directories(chronosynth_backend PUBLIC
    include
    ${MOCKTURTLE_INCLUDE_DIR}
    ${KITTY_INCLUDE_DIR}
)
target_link_libraries(chronosynth_backend PUBLIC
    chronosynth_arbitration
    chronosynth_pipeline_extractor
)

add_executable(test_fpga_backend
    tests/unit/cpp/backend/test_fpga_backend.cpp
)
target_link_libraries(test_fpga_backend chronosynth_backend chronosynth_pipeline_extractor)
target_include_directories(test_fpga_backend PRIVATE
    include
    ${MOCKTURTLE_INCLUDE_DIR}
    ${KITTY_INCLUDE_DIR}
)
# Locate yosys at configure time so this target is self-contained
# (the earlier YOSYS_BINARY_PATH may have gone out of scope by the
# time this block is parsed).
target_compile_definitions(test_fpga_backend PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_fpga_backend COMMAND test_fpga_backend)


# ---------- Task 40: automated FPGA toolchain integration ----------
#
# Yosys is required (located near the top of this file).  nextpnr-
# ice40 and icetime are OPTIONAL: FPGAToolchain detects their absence
# and reports a MISSING ToolRun, not a build or test failure.  This
# keeps the project usable on machines with only Yosys installed.
add_library(chronosynth_toolchain STATIC
    src/toolchain/fpga_toolchain.cpp
)
target_include_directories(chronosynth_toolchain PUBLIC include)
target_link_libraries(chronosynth_toolchain PUBLIC
    nlohmann_json::nlohmann_json
)

add_executable(test_fpga_toolchain
    tests/unit/cpp/toolchain/test_fpga_toolchain.cpp
)
target_include_directories(test_fpga_toolchain PRIVATE include)
target_link_libraries(test_fpga_toolchain PRIVATE chronosynth_toolchain)
target_compile_definitions(test_fpga_toolchain PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}"
)
add_test(NAME test_fpga_toolchain COMMAND test_fpga_toolchain)

# CLI used by tools/run_fpga_toolchain.sh and tools/validate_fpga.py.
add_executable(fpga_toolchain_cli tools/fpga_toolchain_cli.cpp)
target_include_directories(fpga_toolchain_cli PRIVATE include)
target_link_libraries(fpga_toolchain_cli PRIVATE chronosynth_toolchain)

# ---------- Python validator test ----------
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME test_validate_fpga
             COMMAND Python3::Interpreter
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/python/test_validate_fpga.py)
endif()

add_executable(test_llvm_backend
    tests/unit/cpp/backend/test_llvm_backend.cpp
)
target_include_directories(test_llvm_backend PRIVATE include)
target_link_libraries(test_llvm_backend PRIVATE chronosynth_llvm_backend)
add_test(NAME test_llvm_backend COMMAND test_llvm_backend)

# ---------- Task 42: LLVM JIT (KaleidoscopeJIT / lli) ----------
add_library(chronosynth_llvm_jit STATIC src/backend/llvm_jit.cpp)
target_include_directories(chronosynth_llvm_jit PUBLIC include)
target_link_libraries(chronosynth_llvm_jit PUBLIC nlohmann_json::nlohmann_json)

# Try to enable the in-process ORC JIT if LLVM dev libraries are
# available.  If not, we fall back to 'lli' subprocess only — the
# public API is identical in both cases.
if(NOT LLVM_FOUND)
    find_package(LLVM QUIET CONFIG
        HINTS $ENV{LLVM_DIR} /home/msi/llvm-20/lib/cmake/llvm)
endif()
if(LLVM_FOUND)
    target_compile_definitions(chronosynth_llvm_jit PRIVATE CHRONOSYNTH_HAVE_LLVM_ORC)
    target_include_directories(chronosynth_llvm_jit PRIVATE ${LLVM_INCLUDE_DIRS})
    llvm_map_components_to_libnames(LLVM_JIT_COMPONENTS
        core irreader asmparser orcjit native executionengine support passes)
    target_link_libraries(chronosynth_llvm_jit PRIVATE ${LLVM_JIT_COMPONENTS})
    message(STATUS "chronosynth_llvm_jit: ORC JIT enabled (LLVM ${LLVM_PACKAGE_VERSION})")
else()
    message(STATUS "chronosynth_llvm_jit: 'lli' subprocess only (LLVM dev libs not found)")
endif()

# Locate 'lli' for the subprocess fallback.
if(NOT LLI_BINARY)
    find_program(LLI_BINARY NAMES lli lli-20 lli-19 lli-18 lli-17
        HINTS /home/msi/llvm-20/bin $ENV{LLVM_DIR}/../../bin)
endif()
if(LLI_BINARY)
    message(STATUS "chronosynth_llvm_jit: found 'lli' at ${LLI_BINARY}")
    target_compile_definitions(chronosynth_llvm_jit PRIVATE
        CHRONOSYNTH_LLI_PATH="${LLI_BINARY}")
else()
    message(STATUS "chronosynth_llvm_jit: 'lli' not found; subprocess backend will report unavailable")
endif()

add_executable(test_llvm_jit tests/unit/cpp/backend/test_llvm_jit.cpp)
target_include_directories(test_llvm_jit PRIVATE include)
target_link_libraries(test_llvm_jit PRIVATE chronosynth_llvm_jit)
add_test(NAME test_llvm_jit COMMAND test_llvm_jit)

add_executable(chronosynth_jit_cli tools/chronosynth_jit_cli.cpp)
target_include_directories(chronosynth_jit_cli PRIVATE include)
target_link_libraries(chronosynth_jit_cli PRIVATE
    chronosynth_llvm_jit
    nlohmann_json::nlohmann_json)


# Phase 4: validate x86-64 object generation from the end-to-end LLVM IR.
find_program(CHRONOSYNTH_LLC
    NAMES llc
    HINTS /home/msi/llvm-20/bin
    REQUIRED
)

add_test(
    NAME test_x86_object_codegen
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tools/validate_x86_object.sh
            ${CMAKE_CURRENT_BINARY_DIR}/chrono_send_e2e.ll
            ${CMAKE_CURRENT_BINARY_DIR}/phase4/chrono_send_e2e.o
)

set_tests_properties(test_x86_object_codegen PROPERTIES
    DEPENDS test_chrono_send_e2e
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)

# Phase 4: UART protocol unit test
# ---------- Phase 4: host runtime library (Tasks 47-51) ----------
add_library(chronosynth_runtime STATIC
    src/runtime/protocol.cpp
    src/runtime/serial_port.cpp
    src/runtime/host_runtime.cpp
)
target_include_directories(chronosynth_runtime PUBLIC include)
target_link_libraries(chronosynth_runtime PUBLIC nlohmann_json::nlohmann_json)

add_executable(test_protocol tests/unit/cpp/runtime/test_protocol.cpp)
target_link_libraries(test_protocol PRIVATE chronosynth_runtime)
add_test(NAME test_protocol COMMAND test_protocol)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/cpp/runtime/test_serial_port.cpp)
    add_executable(test_serial_port tests/unit/cpp/runtime/test_serial_port.cpp)
    target_link_libraries(test_serial_port PRIVATE chronosynth_runtime util)
    add_test(NAME test_serial_port COMMAND test_serial_port)
endif()

# test_host_runtime.cpp currently has no main(); disabled until fixed
if(FALSE AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/cpp/runtime/test_host_runtime.cpp)
    add_executable(test_host_runtime tests/unit/cpp/runtime/test_host_runtime.cpp)
    target_link_libraries(test_host_runtime PRIVATE chronosynth_runtime util)
    add_test(NAME test_host_runtime COMMAND test_host_runtime)
endif()

add_executable(test_serial_loopback tests/unit/cpp/runtime/test_serial_loopback.cpp)
target_link_libraries(test_serial_loopback PRIVATE chronosynth_runtime util)
add_test(NAME test_serial_loopback COMMAND test_serial_loopback)

add_executable(chronosynth_host
    tools/chronosynth_host_main.cpp
    tools/chrono_program_stub.cpp
)
target_include_directories(chronosynth_host PRIVATE include)
target_link_libraries(chronosynth_host PRIVATE chronosynth_runtime util)

# ---------- Phase 5: Basys 3 FPGA backend & CHIR-to-Verilog ----------
# All Phase-5 targets depend on YOSYS_BINARY (already located at the top
# of this file).  No new external dependencies.
add_library(chronosynth_basys3 STATIC
    src/hardware/basys3_config.cpp
    src/hardware/uart_emitter.cpp
    src/hardware/chir_to_verilog.cpp
)
target_include_directories(chronosynth_basys3 PUBLIC include)
target_link_libraries(chronosynth_basys3 PUBLIC
    chronosynth_fpga_model
    chronosynth_control
)

add_executable(test_basys3_config
    tests/unit/cpp/hardware/test_basys3_config.cpp)
target_link_libraries(test_basys3_config PRIVATE chronosynth_basys3)
add_test(NAME test_basys3_config COMMAND test_basys3_config)

add_executable(test_resource_model
    tests/unit/cpp/hardware/test_resource_model.cpp)
target_link_libraries(test_resource_model PRIVATE chronosynth_basys3)
add_test(NAME test_resource_model COMMAND test_resource_model)

add_executable(test_uart_emitter
    tests/unit/cpp/hardware/test_uart_emitter.cpp)
target_link_libraries(test_uart_emitter PRIVATE chronosynth_basys3)
target_compile_definitions(test_uart_emitter PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}")
add_test(NAME test_uart_emitter COMMAND test_uart_emitter)

add_executable(test_chir_to_verilog
    tests/unit/cpp/hardware/test_chir_to_verilog.cpp)
target_link_libraries(test_chir_to_verilog PRIVATE chronosynth_basys3)
target_compile_definitions(test_chir_to_verilog PRIVATE
    YOSYS_BINARY_PATH="${YOSYS_BINARY}")
add_test(NAME test_chir_to_verilog COMMAND test_chir_to_verilog)
