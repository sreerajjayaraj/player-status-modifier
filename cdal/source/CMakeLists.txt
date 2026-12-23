cmake_minimum_required(VERSION 3.28)
project(PSMCdal VERSION 1.0.229.51 LANGUAGES CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "PSM requires MSVC targeting Windows x64.")
endif()

set(CDAL_SDK_DIR "$ENV{CDAL_SDK}" CACHE PATH "Path to the CDAL SDK")
if(NOT EXISTS "${CDAL_SDK_DIR}/lib/cdal.lib" OR NOT EXISTS "${CDAL_SDK_DIR}/include/cdal/hooks.hpp")
    message(FATAL_ERROR "Set CDAL_SDK_DIR to the CDAL SDK with its x64 import library.")
endif()

add_library(player-status-modifier SHARED
    src/config.cpp
    src/cmm_settings.cpp
    src/dllmain.cpp
    src/logger.cpp
    src/menu_policy.cpp
    src/pack_actor.cpp
    src/stock_code_witness.cpp
    src/pack_resources.cpp
    src/pack_grounded_palm.cpp
    src/pack_damage.cpp
    src/pack_vehicle.cpp
    src/pack_inventory.cpp
    src/version.rc
)
target_include_directories(player-status-modifier PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}" "${CDAL_SDK_DIR}/include")
target_compile_definitions(player-status-modifier PRIVATE CDAL_SHARED NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_features(player-status-modifier PRIVATE cxx_std_23)
target_compile_options(player-status-modifier PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /EHsc /permissive->)
target_link_options(player-status-modifier PRIVATE /Brepro)
target_link_libraries(player-status-modifier PRIVATE "${CDAL_SDK_DIR}/lib/cdal.lib")
set_target_properties(player-status-modifier PROPERTIES OUTPUT_NAME "player-status-modifier-cdal-preview" SUFFIX ".asi")

option(PSM_BUILD_TESTS "Build offline PSM policy tests" OFF)
if(PSM_BUILD_TESTS)
    enable_testing()
    add_executable(menu-config-test ../verification/menu-config-tests.cpp src/config.cpp)
    target_include_directories(menu-config-test PRIVATE src)
    target_compile_definitions(menu-config-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(menu-config-test PRIVATE cxx_std_23)
    add_test(NAME menu-config COMMAND menu-config-test)
    add_library(cmm-psm-host-fixture SHARED ../verification/cmm-host-fixture.cpp)
    target_include_directories(cmm-psm-host-fixture PRIVATE cmm)
    set_target_properties(cmm-psm-host-fixture PROPERTIES OUTPUT_NAME "CrimsonModMenu" SUFFIX ".asi")
    add_executable(cmm-psm-test ../verification/cmm-psm-tests.cpp src/cmm_settings.cpp src/config.cpp src/logger.cpp)
    target_include_directories(cmm-psm-test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}" "${CDAL_SDK_DIR}/include")
    target_compile_definitions(cmm-psm-test PRIVATE CDAL_SHARED NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(cmm-psm-test PRIVATE cxx_std_23)
    add_test(NAME cmm-psm COMMAND cmm-psm-test "$<TARGET_FILE:cmm-psm-host-fixture>")
    foreach(test damage-policy vehicle-policy vehicle-ownership mount-health-trace resource-packed grounded-palm inventory-packed actor-ownership)
        add_executable(${test}-test "../verification/${test}-tests.cpp")
        target_include_directories(${test}-test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}" "${CDAL_SDK_DIR}/include")
        target_compile_definitions(${test}-test PRIVATE CDAL_SHARED NOMINMAX WIN32_LEAN_AND_MEAN)
        target_compile_features(${test}-test PRIVATE cxx_std_23)
        target_link_libraries(${test}-test PRIVATE "${CDAL_SDK_DIR}/lib/cdal.lib")
        add_test(NAME ${test} COMMAND ${test}-test)
        set_tests_properties(${test} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CDAL_SDK_DIR}/lib")
    endforeach()
endif()

# Optional integration tests require the user's local stock game image and CDAL data.
if(PSM_BUILD_TESTS AND PSM_INVENTORY_TEST_IMAGE AND PSM_INVENTORY_TEST_DATA)
    file(SHA256 "${PSM_INVENTORY_TEST_IMAGE}" inventory_test_sha256)
    if(inventory_test_sha256 STREQUAL "99663eedd467a04b4c79dc1bd250003c9be49e39043eba853052efdb0c4ada8b")
        set(inventory_version "4014")
    elseif(inventory_test_sha256 STREQUAL "0b51531ccd56e3699c6aee3101171ca3379a506ed5857308c35d35fb7859fe1e")
        set(inventory_version "4090")
    else()
        message(FATAL_ERROR "The integration fixture requires a verified Steam 4014 or 4090 image.")
    endif()
    add_executable(inventory-startup-test ../verification/inventory-startup-tests.cpp)
    target_include_directories(inventory-startup-test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}" "${CDAL_SDK_DIR}/include")
    target_compile_definitions(inventory-startup-test PRIVATE CDAL_SHARED NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(inventory-startup-test PRIVATE cxx_std_23)
    target_link_libraries(inventory-startup-test PRIVATE "${CDAL_SDK_DIR}/lib/cdal.lib")
    foreach(mode stock kaehotic-first psm-first between unknown chain other-role mid patch interior address unhooked)
        add_test(NAME inventory-${mode} COMMAND inventory-startup-test
            "${PSM_INVENTORY_TEST_IMAGE}" "${PSM_INVENTORY_TEST_DATA}" "${mode}")
        set_tests_properties(inventory-${mode} PROPERTIES RUN_SERIAL TRUE
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CDAL_SDK_DIR}/lib")
    endforeach()
    add_test(NAME inventory-3999 COMMAND inventory-packed-test
        "${PSM_INVENTORY_TEST_DATA}/cdal-1.0.0.3850.cdal" "${PSM_INVENTORY_TEST_DATA}/cdal-1.0.0.3999.cdal")
    add_test(NAME inventory-exact COMMAND inventory-packed-test
        "${PSM_INVENTORY_TEST_DATA}/cdal-1.0.0.3850.cdal" "${PSM_INVENTORY_TEST_DATA}/cdal-1.0.0.${inventory_version}.cdal")
    set_tests_properties(inventory-exact inventory-3999 PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CDAL_SDK_DIR}/lib")
endif()

# Standalone probe for an exact local image and private data directory.
# It is intentionally separate from the historical 4014 inventory scenarios.
if(PSM_BUILD_TESTS)
    add_executable(mapped-startup-test ../verification/mapped-startup.cpp
        src/pack_actor.cpp src/stock_code_witness.cpp src/pack_resources.cpp
        src/pack_grounded_palm.cpp src/pack_damage.cpp src/pack_vehicle.cpp src/pack_inventory.cpp)
    target_include_directories(mapped-startup-test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}" "${CDAL_SDK_DIR}/include")
    target_compile_definitions(mapped-startup-test PRIVATE CDAL_SHARED NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(mapped-startup-test PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/../verification/mapped-host.h")
    target_compile_features(mapped-startup-test PRIVATE cxx_std_23)
    target_link_libraries(mapped-startup-test PRIVATE "${CDAL_SDK_DIR}/lib/cdal.lib")
    target_link_options(mapped-startup-test PRIVATE /BASE:0x190000000)
endif()
