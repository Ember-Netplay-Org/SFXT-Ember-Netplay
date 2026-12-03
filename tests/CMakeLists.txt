# SFxT's tests. Each area registers its own in tests/<area>/<name>.cmake (included here, sorted), so packages add
# tests without editing this file; an area that cannot run on the build PC is listed in the top-level CMakeLists.txt
# (SFXT_PARKED_TEST_AREAS).
# scripts/build.ps1 runs them with ctest, and
#   ctest --test-dir <build folder> -L <label>
# runs a family. Every test is named Sfxt* and carries labels from BUILD_PLAN D16.
set(SFXT_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(SFXT_TEST_LABELS unit ggpo network script ui)
# Tests that bind loopback UDP ports: several close a socket and hand its port to GGPO a moment later, so no two of
# them run together (CTest's RESOURCE_LOCK).
set(SFXT_TEST_LOCKS loopback_udp_ports)

# Every SFxT test executable, so the test script can build them without building all of Ember.
add_custom_target(SfxtTests)

#   sfxt_test_labels(<test> <label...>)
# For tests registered by hand (add_test with arguments): checks the labels and sets them.
function(sfxt_test_labels test)
    if(ARGC LESS 2)
        message(FATAL_ERROR "sfxt_test_labels(${test}): needs a label")
    endif()
    foreach(label IN LISTS ARGN)
        if(NOT label IN_LIST SFXT_TEST_LABELS)
            message(FATAL_ERROR "sfxt_test_labels(${test}): '${label}' is not one of ${SFXT_TEST_LABELS}")
        endif()
    endforeach()
    set_tests_properties(${test} PROPERTIES LABELS "${ARGN}")
endfunction()

#   sfxt_test_locks(<test> <lock...>)
# Names the locks (SFXT_TEST_LOCKS) a registered test holds while it runs.
function(sfxt_test_locks test)
    if(ARGC LESS 2)
        message(FATAL_ERROR "sfxt_test_locks(${test}): needs a lock")
    endif()
    foreach(lock IN LISTS ARGN)
        if(NOT lock IN_LIST SFXT_TEST_LOCKS)
            message(FATAL_ERROR "sfxt_test_locks(${test}): '${lock}' is not one of ${SFXT_TEST_LOCKS}")
        endif()
    endforeach()
    set_tests_properties(${test} PROPERTIES RESOURCE_LOCK "${ARGN}")
endfunction()

#   sfxt_add_unit_test(NAME <Name> LABELS <label...> SOURCES <files...> [LIBS ...] [STD ...] [TIMEOUT ...]
#       [SKIP_RETURN_CODE ...] [LOCKS ...])
# One test executable (target <Name>Test), run once without arguments as the CTest test <Name>, with the labels, the
# shared test headers (tests/support), SFXT_TEST_DATA_DIR and the SfxtTests target. Relative SOURCES are relative to
# the calling .cmake file's area folder.
function(sfxt_add_unit_test)
    set(single NAME STD TIMEOUT SKIP_RETURN_CODE)
    set(multi LABELS SOURCES LIBS LOCKS)
    cmake_parse_arguments(PARSE_ARGV 0 arg "" "${single}" "${multi}")
    if(arg_UNPARSED_ARGUMENTS OR NOT arg_NAME MATCHES "^Sfxt" OR NOT arg_LABELS OR NOT arg_SOURCES)
        message(FATAL_ERROR "sfxt_add_unit_test(${arg_NAME}): needs NAME Sfxt*, LABELS and SOURCES "
            "(unexpected: ${arg_UNPARSED_ARGUMENTS})")
    endif()
    set(sources "")
    foreach(source IN LISTS arg_SOURCES)
        if(NOT IS_ABSOLUTE "${source}")
            set(source "${CMAKE_CURRENT_LIST_DIR}/${source}")
        endif()
        list(APPEND sources "${source}")
    endforeach()
    set(target ${arg_NAME}Test)
    add_executable(${target} ${sources})
    if(arg_STD)
        target_compile_features(${target} PRIVATE cxx_std_${arg_STD})
    endif()
    if(arg_LIBS)
        target_link_libraries(${target} PRIVATE ${arg_LIBS})
    endif()
    add_test(NAME ${arg_NAME} COMMAND ${target})
    foreach(property TIMEOUT SKIP_RETURN_CODE)
        if(DEFINED arg_${property})
            set_tests_properties(${arg_NAME} PROPERTIES ${property} ${arg_${property}})
        endif()
    endforeach()
    if(arg_LOCKS)
        sfxt_test_locks(${arg_NAME} ${arg_LOCKS})
    endif()
    target_include_directories(${arg_NAME}Test PRIVATE "${SFXT_TESTS_DIR}/support" "${CMAKE_CURRENT_LIST_DIR}")
    target_compile_definitions(${arg_NAME}Test PRIVATE SFXT_TEST_DATA_DIR="${SFXT_TESTS_DIR}/data")
    sfxt_test_labels(${arg_NAME} ${arg_LABELS})
    add_dependencies(SfxtTests ${arg_NAME}Test)
endfunction()

file(GLOB SFXT_TEST_AREAS CONFIGURE_DEPENDS "${SFXT_TESTS_DIR}/*/*.cmake")
list(SORT SFXT_TEST_AREAS)
foreach(area IN LISTS SFXT_TEST_AREAS)
    file(RELATIVE_PATH name "${SFXT_TESTS_DIR}" "${area}")
    string(REGEX REPLACE "[.]cmake$" "" name "${name}")
    if(NOT name IN_LIST SFXT_PARKED_TEST_AREAS)
        include("${area}")
    endif()
endforeach()
