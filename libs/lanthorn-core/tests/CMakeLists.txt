# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 REQUIRED COMPONENTS Test Network)

# Shared test isolation from phosphor-libs (a private D-Bus session and a
# per-test XDG sandbox), with stand-ins for a standalone configure of this
# library, where the module is not on the path.
if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

function(lanthorncore_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_compile_features(${_name} PRIVATE cxx_std_23)
    target_link_libraries(${_name} PRIVATE Qt6::Test Qt6::Core LanthornCore::LanthornCore)
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    phosphor_append_test_environment(${_name} "GREETD_SOCK=")
    set_tests_properties(${_name} PROPERTIES LABELS "lanthorncore")
endfunction()

lanthorncore_add_test(test_lanthorn_core_version test_version.cpp)
lanthorncore_add_test(test_path_safety test_path_safety.cpp)
lanthorncore_add_test(test_greetd_client test_greetd_client.cpp)
target_link_libraries(test_greetd_client PRIVATE Qt6::Network)
lanthorncore_add_test(test_session_catalog test_session_catalog.cpp)
lanthorncore_add_test(test_user_catalog test_user_catalog.cpp)
lanthorncore_add_test(test_greeter_config_and_registry test_greeter_config_and_registry.cpp)
lanthorncore_add_test(test_look_exporter test_look_exporter.cpp)
lanthorncore_add_test(test_greeter_model test_greeter_model.cpp)
target_link_libraries(test_greeter_model PRIVATE Qt6::Network)
