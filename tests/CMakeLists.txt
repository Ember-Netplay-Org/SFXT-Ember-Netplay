# SFxT's tests. Each area registers its own in tests/<area>/<name>.cmake (included here, sorted), so packages add
# tests without editing this file. scripts/test.ps1 builds the SfxtTests target and runs
#   ctest --test-dir out\sfxt -L <label>
# Every test is named Sfxt* and carries labels from BUILD_PLAN D16.
set(SFXT_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(SFXT_TEST_LABELS unit ggpo network script ui)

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

#   sfxt_add_unit_test(NAME <Name> LABELS <label...> SOURCES <files...> [LIBS ...] [STD ...] [TIMEOUT ...]
#       [SKIP_RETURN_CODE ...] [LOCKS ...])
# Ember's sf4e_add_unit_test (target <Name>Test, run once without arguments as <Name>), plus the labels, the shared
# test headers (tests/support), SFXT_TEST_DATA_DIR and the SfxtTests target. Relative SOURCES are relative to the
# calling .cmake file's area folder.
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
    # The rest goes to Ember's helper as given; it checks the values.
    set(forward "")
    foreach(keyword STD TIMEOUT SKIP_RETURN_CODE LIBS LOCKS)
        if(DEFINED arg_${keyword})
            list(APPEND forward ${keyword} ${arg_${keyword}})
        endif()
    endforeach()
    sf4e_add_unit_test(NAME ${arg_NAME} SOURCES ${sources} ${forward})
    target_include_directories(${arg_NAME}Test PRIVATE "${SFXT_TESTS_DIR}/support" "${CMAKE_CURRENT_LIST_DIR}")
    target_compile_definitions(${arg_NAME}Test PRIVATE SFXT_TEST_DATA_DIR="${SFXT_TESTS_DIR}/data")
    sfxt_test_labels(${arg_NAME} ${arg_LABELS})
    add_dependencies(SfxtTests ${arg_NAME}Test)
endfunction()

file(GLOB SFXT_TEST_AREAS CONFIGURE_DEPENDS "${SFXT_TESTS_DIR}/*/*.cmake")
list(SORT SFXT_TEST_AREAS)
foreach(area IN LISTS SFXT_TEST_AREAS)
    include("${area}")
endforeach()
