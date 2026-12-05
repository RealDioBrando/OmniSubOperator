if(NOT DEFINED BUILD_DIR OR NOT DEFINED PROJECT_ROOT OR
   NOT DEFINED GENERATOR OR NOT DEFINED BUILD_TYPE)
    message(FATAL_ERROR "missing installed-consumer test arguments")
endif()

set(prefix "${BUILD_DIR}/installed-prefix")
set(consumer_build "${BUILD_DIR}/installed-consumer-build")
file(REMOVE_RECURSE "${prefix}" "${consumer_build}")

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --prefix "${prefix}"
            --config "${BUILD_TYPE}"
    RESULT_VARIABLE install_result
    OUTPUT_VARIABLE install_output
    ERROR_VARIABLE install_error)
if(NOT install_result EQUAL 0)
    message(FATAL_ERROR
        "install failed:\n${install_output}\n${install_error}")
endif()

foreach(private_path include/kernel include/adapters)
    if(EXISTS "${prefix}/${private_path}")
        message(FATAL_ERROR
            "private header path leaked into aggregate install: ${private_path}")
    endif()
endforeach()

set(library_dir "")
if(DEFINED INSTALL_LIBDIR AND INSTALL_LIBDIR)
    if(IS_ABSOLUTE "${INSTALL_LIBDIR}")
        set(candidate_dir "${INSTALL_LIBDIR}")
    else()
        set(candidate_dir "${prefix}/${INSTALL_LIBDIR}")
    endif()
    if(EXISTS
       "${candidate_dir}/cmake/OmniSubOpAggregateV3/OmniSubOpAggregateV3Config.cmake")
        set(library_dir "${candidate_dir}")
    endif()
endif()

if(NOT library_dir)
    foreach(candidate lib lib64)
        if(EXISTS
           "${prefix}/${candidate}/cmake/OmniSubOpAggregateV3/OmniSubOpAggregateV3Config.cmake")
            set(library_dir "${prefix}/${candidate}")
            break()
        endif()
    endforeach()
endif()

if(NOT library_dir)
    message(FATAL_ERROR
        "installed aggregate package not found under lib or lib64 "
        "(CMAKE_INSTALL_LIBDIR=${INSTALL_LIBDIR})")
endif()

set(package_dir "${library_dir}/cmake/OmniSubOpAggregateV3")
message(STATUS "installed aggregate package dir: ${package_dir}")

set(consumer_toolchain_args
    "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")

execute_process(
    COMMAND "${CMAKE_COMMAND}"
        -S "${PROJECT_ROOT}/tests/install/consumer"
        -B "${consumer_build}"
        -G "${GENERATOR}"
        ${consumer_toolchain_args}
        "-DCMAKE_PREFIX_PATH=${prefix}"
        "-DOmniSubOpAggregateV3_DIR=${package_dir}"
        "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    RESULT_VARIABLE configure_result
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error)
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR
        "installed consumer configure failed:\n${configure_output}\n${configure_error}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${consumer_build}"
            --config "${BUILD_TYPE}"
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error)
if(NOT build_result EQUAL 0)
    message(FATAL_ERROR
        "installed consumer build failed:\n${build_output}\n${build_error}")
endif()

set(ENV{LD_LIBRARY_PATH} "${library_dir}:$ENV{LD_LIBRARY_PATH}")
set(executable "${consumer_build}/bin/AggregateV3InstalledConsumer")
execute_process(
    COMMAND "${executable}"
    RESULT_VARIABLE run_result
    OUTPUT_VARIABLE run_output
    ERROR_VARIABLE run_error)
if(NOT run_result EQUAL 0)
    message(FATAL_ERROR
        "installed consumer run failed:\n${run_output}\n${run_error}")
endif()
message(STATUS "${run_output}")
