# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Qt6 REQUIRED COMPONENTS Test Network)

# Shared test isolation from phosphor-libs: a private D-Bus session and a
# per-test XDG sandbox.
include(PhosphorTestIsolation)

function(lanthorn_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_link_libraries(${_name} PRIVATE Qt6::Test Qt6::Network lanthorn_ui lanthorn_uiplugin)
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    phosphor_append_test_environment(${_name}
        "QT_QPA_PLATFORM=offscreen"
        "QT_QUICK_BACKEND=software"
        "GREETD_SOCK="
        "PHOSPHOR_SOCKET="
    )
endfunction()

lanthorn_add_test(test_main_window test_main_window.cpp)
lanthorn_add_test(test_greeter_ui test_greeter_ui.cpp)
lanthorn_add_test(test_kiosk_bridge test_kiosk_bridge.cpp)

set(LANTHORN_PHOSPHOR_BIN "" CACHE FILEPATH
    "Optional path to a phosphor compositor binary for kiosk integration smoke checks")

lanthorn_add_test(test_kiosk_integration test_kiosk_integration.cpp)
add_dependencies(test_kiosk_integration lanthorn)
target_compile_definitions(test_kiosk_integration
    PRIVATE
        LANTHORN_BIN_PATH="$<TARGET_FILE:lanthorn>"
)
if(LANTHORN_PHOSPHOR_BIN)
    target_compile_definitions(test_kiosk_integration
        PRIVATE
            LANTHORN_DEFAULT_PHOSPHOR_BIN="${LANTHORN_PHOSPHOR_BIN}"
    )
endif()
