find_package(Catch2 CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)

enable_testing()

# The default-build check uses a trap script rather than an installed PHP.
configure_file(php-cxx/default-build-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/php-cxx-default-build-test.cmake" @ONLY)
add_test(NAME php-cxx-default-build-test COMMAND ${CMAKE_COMMAND}
    -P "${CMAKE_CURRENT_BINARY_DIR}/php-cxx-default-build-test.cmake")
if(TARGET php-cxx)
    add_subdirectory(php-cxx)
endif()
if(TARGET jobu-php)
    add_subdirectory(jobu-php)
endif()
if(TARGET tui)
    add_executable(tui-application-test tui-application-test.cpp)
    target_link_libraries(tui-application-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-application-test COMMAND tui-application-test)

    add_executable(tui-box-layout-test tui-box-layout-test.cpp)
    target_link_libraries(tui-box-layout-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-box-layout-test COMMAND tui-box-layout-test)

    add_executable(tui-enabled-test tui-enabled-test.cpp)
    target_link_libraries(tui-enabled-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-enabled-test COMMAND tui-enabled-test)

    add_executable(tui-events-test tui-events-test.cpp)
    target_link_libraries(tui-events-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-events-test COMMAND tui-events-test)

    add_executable(tui-focus-test tui-focus-test.cpp)
    target_link_libraries(tui-focus-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-focus-test COMMAND tui-focus-test)

    add_executable(tui-geometry-test tui-geometry-test.cpp)
    target_link_libraries(tui-geometry-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-geometry-test COMMAND tui-geometry-test)

    add_executable(tui-input-events-test tui-input-events-test.cpp)
    target_link_libraries(tui-input-events-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-input-events-test COMMAND tui-input-events-test)

    add_executable(tui-keyboard-test tui-keyboard-test.cpp)
    target_link_libraries(tui-keyboard-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-keyboard-test COMMAND tui-keyboard-test)

    add_executable(tui-invalidation-test tui-invalidation-test.cpp)
    target_include_directories(tui-invalidation-test PRIVATE ../src/tui)
    target_link_libraries(tui-invalidation-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-invalidation-test COMMAND tui-invalidation-test)

    add_executable(tui-label-test tui-label-test.cpp)
    target_include_directories(tui-label-test PRIVATE ../src/tui)
    target_link_libraries(tui-label-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-label-test COMMAND tui-label-test)

    add_executable(tui-layout-test tui-layout-test.cpp)
    target_link_libraries(tui-layout-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-layout-test COMMAND tui-layout-test)

    add_executable(tui-layout-invalidation-test tui-layout-invalidation-test.cpp)
    target_include_directories(tui-layout-invalidation-test PRIVATE ../src/tui)
    target_link_libraries(tui-layout-invalidation-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-layout-invalidation-test COMMAND tui-layout-invalidation-test)

    add_executable(tui-layout-allocation-test tui-layout-allocation-test.cpp)
    target_include_directories(tui-layout-allocation-test PRIVATE ../src/tui)
    target_link_libraries(tui-layout-allocation-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-layout-allocation-test COMMAND tui-layout-allocation-test)

    add_executable(tui-mouse-test tui-mouse-test.cpp)
    target_link_libraries(tui-mouse-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-mouse-test COMMAND tui-mouse-test)

    add_executable(tui-paint-event-test tui-paint-event-test.cpp)
    target_include_directories(tui-paint-event-test PRIVATE ../src/tui)
    target_link_libraries(tui-paint-event-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-paint-event-test COMMAND tui-paint-event-test)

    add_executable(tui-painter-test tui-painter-test.cpp)
    target_link_libraries(tui-painter-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-painter-test COMMAND tui-painter-test)

    add_executable(tui-renderer-test tui-renderer-test.cpp)
    target_include_directories(tui-renderer-test PRIVATE ../src/tui)
    target_link_libraries(tui-renderer-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-renderer-test COMMAND tui-renderer-test)

    add_executable(tui-screen-buffer-test tui-screen-buffer-test.cpp)
    target_include_directories(tui-screen-buffer-test PRIVATE ../src/tui)
    target_link_libraries(tui-screen-buffer-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-screen-buffer-test COMMAND tui-screen-buffer-test)

    add_executable(tui-smoke-test sdk-consumer/tui.cpp)
    target_link_libraries(tui-smoke-test PRIVATE JobU::tui)
    add_test(NAME tui-smoke-test COMMAND tui-smoke-test)

    add_executable(tui-text-test tui-text-test.cpp)
    target_include_directories(tui-text-test PRIVATE ../src/tui)
    target_link_libraries(tui-text-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-text-test COMMAND tui-text-test)

    add_executable(tui-text-scanner-test tui-text-scanner-test.cpp)
    target_include_directories(tui-text-scanner-test PRIVATE ../src/tui)
    target_link_libraries(tui-text-scanner-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-text-scanner-test COMMAND tui-text-scanner-test)

    add_executable(tui-traversal-test tui-traversal-test.cpp)
    target_include_directories(tui-traversal-test PRIVATE ../src/tui)
    target_link_libraries(tui-traversal-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-traversal-test COMMAND tui-traversal-test)

    add_executable(tui-unicode-test tui-unicode-test.cpp)
    target_include_directories(tui-unicode-test PRIVATE ../src/tui)
    target_link_libraries(tui-unicode-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-unicode-test COMMAND tui-unicode-test)

    add_executable(tui-widget-test tui-widget-test.cpp)
    target_link_libraries(tui-widget-test PRIVATE tui Catch2::Catch2WithMain)
    add_test(NAME tui-widget-test COMMAND tui-widget-test)
endif()

# Installation is checked in a fresh private prefix. No deployment identities or
# service-manager access are required. The SDK gate uses independent consumers.
get_property(JOBU_INSTALL_LIBRARIES GLOBAL PROPERTY JOBU_INSTALL_LIBRARIES)
get_property(JOBU_INSTALL_MODULES GLOBAL PROPERTY JOBU_INSTALL_MODULES)
get_property(JOBU_INSTALL_PUBLIC_HEADERS GLOBAL PROPERTY JOBU_INSTALL_PUBLIC_HEADERS)
get_property(JOBU_INSTALL_HEADERS GLOBAL PROPERTY JOBU_INSTALL_HEADERS)
get_property(JOBU_INSTALL_APPLICATIONS GLOBAL PROPERTY JOBU_INSTALL_APPLICATIONS)
include(jobu-installed-header-probe.cmake)
configure_file(jobu-install-manifest.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-install-manifest.cmake" @ONLY)
configure_file(jobu-install-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-install-test.cmake" @ONLY)
add_test(NAME jobu-install-test COMMAND ${CMAKE_COMMAND}
    "-Dtest_configuration=$<CONFIG>"
    -P "${CMAKE_CURRENT_BINARY_DIR}/jobu-install-test.cmake")
set_tests_properties(jobu-install-test PROPERTIES TIMEOUT 180
    SKIP_REGULAR_EXPRESSION "Unsupported install-test layout:")

configure_file(jobu-runtime-layout-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-runtime-layout-test.cmake" @ONLY)
set(runtime_layout_daemon "")
if(TARGET jobud)
    # The worker uses a copied installed executable only for the README's
    # read-only check command. It never starts the daemon in this stage.
    set(runtime_layout_daemon "$<TARGET_FILE:jobud>")
endif()
# The shared runner intentionally has a small interface. Supply the optional
# executable via a generated wrapper rather than extend that interface.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/jobu-runtime-layout-worker-$<CONFIG>.cmake"
    CONTENT "set(jobud [==[${runtime_layout_daemon}]==])\ninclude([==[${CMAKE_CURRENT_BINARY_DIR}/jobu-runtime-layout-test.cmake]==])\n")
add_test(NAME jobu-runtime-layout-test COMMAND ${CMAKE_COMMAND}
    -Dtest_name=jobu-runtime-layout-test
    "-Dtest_script=${CMAKE_CURRENT_BINARY_DIR}/jobu-runtime-layout-worker-$<CONFIG>.cmake"
    "-Devidence_directory=${PROJECT_BINARY_DIR}/jobu-test-logs/jobu-runtime-layout-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/jobu-test-runner.cmake")
set_tests_properties(jobu-runtime-layout-test PROPERTIES TIMEOUT 180)

include(jobu-sdk-test.cmake)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND TARGET jobud)
    # This producer compiles the actual temporary prefix into both applications.
    # Reuse toolchain hints only; never inherit operational paths or install staging.
    set(fresh_install_cache "${JOBU_SDK_CONSUMER_CACHE}")
    foreach(variable CMAKE_PREFIX_PATH nlohmann_json_DIR nlohmann_json_ROOT OPENSSL_ROOT_DIR)
        if(DEFINED ${variable} AND NOT "${${variable}}" MATCHES "-NOTFOUND$")
            string(APPEND fresh_install_cache "set(${variable} [==[${${variable}}]==] CACHE STRING \"\" FORCE)\n")
        endif()
    endforeach()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/jobu-fresh-install-cache.cmake" "${fresh_install_cache}")

    add_executable(jobu-fresh-install-lifecycle jobu-fresh-install-lifecycle.cpp)
    target_link_libraries(jobu-fresh-install-lifecycle PRIVATE core jobu-version-private)
    configure_file(jobu-fresh-install-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-fresh-install-test.cmake" @ONLY)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/jobu-fresh-install-worker-$<CONFIG>.cmake"
        CONTENT "set(lifecycle_helper [==[$<TARGET_FILE:jobu-fresh-install-lifecycle>]==])\ninclude([==[${CMAKE_CURRENT_BINARY_DIR}/jobu-fresh-install-test.cmake]==])\n")
    add_test(NAME jobu-fresh-install-test COMMAND ${CMAKE_COMMAND}
        -Dtest_name=jobu-fresh-install-test
        "-Dtest_script=${CMAKE_CURRENT_BINARY_DIR}/jobu-fresh-install-worker-$<CONFIG>.cmake"
        "-Devidence_directory=${PROJECT_BINARY_DIR}/jobu-test-logs/jobu-fresh-install-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/jobu-test-runner.cmake")
    set_tests_properties(jobu-fresh-install-test PROPERTIES TIMEOUT 1200
        SKIP_REGULAR_EXPRESSION "Fresh installed startup skipped: ordinary user required")
endif()

configure_file(jobu-package-cache.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-package-cache.cmake" @ONLY)
configure_file(jobu-package-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-package-test.cmake" @ONLY)
add_test(NAME jobu-package-test COMMAND ${CMAKE_COMMAND}
    "-Dtest_configuration=$<CONFIG>" -Dtest_name=jobu-package-test
    "-Dtest_script=${CMAKE_CURRENT_BINARY_DIR}/jobu-package-test.cmake"
    "-Devidence_directory=${PROJECT_BINARY_DIR}/jobu-test-logs/jobu-package-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/jobu-test-runner.cmake")
set_tests_properties(jobu-package-test PROPERTIES TIMEOUT 1800
    SKIP_REGULAR_EXPRESSION "Unsupported package-test layout:")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    configure_file(jobu-systemd-test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/jobu-systemd-test.cmake" @ONLY)
    add_test(NAME jobu-systemd-test COMMAND ${CMAKE_COMMAND} -Dtest_name=jobu-systemd-test
        "-Dtest_script=${CMAKE_CURRENT_BINARY_DIR}/jobu-systemd-test.cmake"
        "-Devidence_directory=${PROJECT_BINARY_DIR}/jobu-test-logs/jobu-systemd-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/jobu-test-runner.cmake")
    set_tests_properties(jobu-systemd-test PROPERTIES TIMEOUT 180)
    # Keep the runner's cleanup/log contract without adding source parameters to
    # its shared interface; the readiness worker supplies its own source root.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/jobu-readiness-test.cmake"
        "set(jobu_source [==[${PROJECT_SOURCE_DIR}]==])\ninclude([==[${CMAKE_CURRENT_SOURCE_DIR}/jobu-readiness-test.cmake]==])\n")
    add_test(NAME jobu-readiness-test COMMAND ${CMAKE_COMMAND} -Dtest_name=jobu-readiness-test
        "-Dtest_script=${CMAKE_CURRENT_BINARY_DIR}/jobu-readiness-test.cmake"
        "-Devidence_directory=${PROJECT_BINARY_DIR}/jobu-test-logs/jobu-readiness-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/jobu-test-runner.cmake")
    set_tests_properties(jobu-readiness-test PROPERTIES TIMEOUT 60)
endif()

# Generic forwarding/fault support, independent of SQLite and JobU.
add_executable(fault-database-driver-test
    fault-database-driver-test.cpp support/fault_database_driver.cpp support/fake_database_driver.cpp)
target_link_libraries(fault-database-driver-test PRIVATE db Catch2::Catch2WithMain)
add_test(NAME fault-database-driver-test COMMAND $<TARGET_FILE:fault-database-driver-test>)

foreach(DB_DRIVER_HEADER driver driver_query database)
    set(TARGET "db-${DB_DRIVER_HEADER}-public-header-test")
    add_executable(${TARGET} db-driver-public-header-test.cpp)
    target_compile_definitions(${TARGET} PRIVATE DB_DRIVER_HEADER="${DB_DRIVER_HEADER}.hpp")
    target_link_libraries(${TARGET} PRIVATE db)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
endforeach()

# Process contract and deterministic request preparation (no child launch).
add_executable(process-public-header-test process-public-header-test.cpp)
target_link_libraries(process-public-header-test PRIVATE core)
add_test(NAME process-public-header-test COMMAND $<TARGET_FILE:process-public-header-test>)

add_executable(process-request-test process-request-test.cpp)
target_link_libraries(process-request-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME process-request-test COMMAND $<TARGET_FILE:process-request-test>)

add_executable(process-test process-test.cpp)
target_link_libraries(process-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME process-test COMMAND $<TARGET_FILE:process-test>)

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    add_executable(process-test-helper process-test-helper.cpp)
    target_link_libraries(process-test-helper PRIVATE core)
    # Preserve the established Linux target name used by focused CI invocations.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(PROCESS_NATIVE_TEST process-linux-test)
    else()
        set(PROCESS_NATIVE_TEST process-posix-test)
    endif()
    add_executable(${PROCESS_NATIVE_TEST} process-posix-test.cpp support/temporary_directory.cpp)
    target_link_libraries(${PROCESS_NATIVE_TEST} PRIVATE core Catch2::Catch2WithMain)
    target_compile_definitions(${PROCESS_NATIVE_TEST} PRIVATE PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(${PROCESS_NATIVE_TEST} process-test-helper)
    add_test(NAME ${PROCESS_NATIVE_TEST} COMMAND $<TARGET_FILE:${PROCESS_NATIVE_TEST}>)
    set_tests_properties(${PROCESS_NATIVE_TEST} PROPERTIES TIMEOUT 30)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    add_executable(process-macos-test process-macos-test.cpp)
    target_link_libraries(process-macos-test PRIVATE core Catch2::Catch2WithMain)
    add_test(NAME process-macos-test COMMAND $<TARGET_FILE:process-macos-test>)
    set_tests_properties(process-macos-test PROPERTIES TIMEOUT 30)
endif()

# Object test
set(TARGET "object-test")
add_executable(${TARGET} object-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU attribute test
set(TARGET "attribute-test")
add_executable(${TARGET} attribute-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU standard attribute registry, materialization, and public JSON test
set(TARGET "attribute-materialization-test")
add_executable(${TARGET} attribute-materialization-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU retry policy calculation test
set(TARGET "retry-policy-test")
add_executable(${TARGET} retry-policy-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Recovery-specific retry policy (no backend required).
add_executable(recovery-retry-policy-test recovery-retry-policy-test.cpp)
target_link_libraries(recovery-retry-policy-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME recovery-retry-policy-test COMMAND $<TARGET_FILE:recovery-retry-policy-test>)

# Execution event values and bounded numeric diagnostics (no runner or backend required).
add_executable(jobu-execution-events-test jobu-execution-events-test.cpp)
target_link_libraries(jobu-execution-events-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME jobu-execution-events-test COMMAND $<TARGET_FILE:jobu-execution-events-test>)

# JobU operation-context storage failure policy (no backend required).
set(TARGET "storage-failure-test")
add_executable(${TARGET} storage-failure-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Management admission and failure boundaries (no backend required).
add_executable(management-admission-test management-admission-test.cpp support/fake_database_driver.cpp)
target_link_libraries(management-admission-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME management-admission-test COMMAND $<TARGET_FILE:management-admission-test>)

# JobU HTTP retry classification and safe result policy test
set(TARGET "http-retry-test")
add_executable(${TARGET} http-retry-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU HTTP attempt executor and deterministic fake-client test
set(TARGET "http-attempt-executor-test")
add_executable(${TARGET}
    http-attempt-executor-test.cpp
    support/fake_http_client.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu-http Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU UTC timestamp test
set(TARGET "utc-timestamp-test")
add_executable(${TARGET} utc-timestamp-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU cron expression and local calendar search test
set(TARGET "cron-expression-test")
add_executable(${TARGET} cron-expression-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU checked TZif and POSIX-footer reader test
set(TARGET "cron-timezone-test")
add_executable(${TARGET}
    cron-timezone-test.cpp
    support/temporary_directory.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU domain storage adapter test
set(TARGET "domain-storage-test")
add_executable(${TARGET} domain-storage-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU system information test
set(TARGET "system-info-test")
add_executable(${TARGET} system-info-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU transport-independent system information RPC test
set(TARGET "system-info-rpc-test")
add_executable(${TARGET}
    system-info-rpc-test.cpp
    support/memory_io_device.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU transport-independent management JSON test
set(TARGET "management-json-test")
add_executable(${TARGET} management-json-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU transport-independent job management JSON test
set(TARGET "job-management-json-test")
add_executable(${TARGET} job-management-json-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# History contracts and cursor ownership before repository query integration.
add_executable(history-json-test history-json-test.cpp)
target_link_libraries(history-json-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME history-json-test COMMAND $<TARGET_FILE:history-json-test>)

add_executable(protocol-docs-test protocol-docs-test.cpp)
target_link_libraries(protocol-docs-test PRIVATE jobu rpc Catch2::Catch2WithMain)
target_compile_definitions(protocol-docs-test PRIVATE
    JOBU_DOC_EXAMPLE_DIR="${PROJECT_SOURCE_DIR}/docs/protocol/examples")
add_test(NAME protocol-docs-test COMMAND $<TARGET_FILE:protocol-docs-test>)

add_executable(statistics-json-test statistics-json-test.cpp)
target_link_libraries(statistics-json-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME statistics-json-test COMMAND $<TARGET_FILE:statistics-json-test>)

add_executable(control-json-test control-json-test.cpp)
target_link_libraries(control-json-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME control-json-test COMMAND $<TARGET_FILE:control-json-test>)

add_executable(history-cursor-test history-cursor-test.cpp)
target_link_libraries(history-cursor-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME history-cursor-test COMMAND $<TARGET_FILE:history-cursor-test>)

# New-input admission remains separate from stored-payload decoding.
add_executable(job-payload-admission-test job-payload-admission-test.cpp)
target_link_libraries(job-payload-admission-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME job-payload-admission-test COMMAND $<TARGET_FILE:job-payload-admission-test>)

# JobU HTTP payload decoding and validation test
set(TARGET "http-job-payload-test")
add_executable(${TARGET} http-job-payload-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU CLI payload decoding and Process-boundary validation test
set(TARGET "cli-job-payload-test")
add_executable(${TARGET} cli-job-payload-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Shared durable template grammar and concrete-decoder boundary.
add_executable(payload-preparation-test payload-preparation-test.cpp)
target_link_libraries(payload-preparation-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME payload-preparation-test COMMAND $<TARGET_FILE:payload-preparation-test>)

add_executable(payload-template-test payload-template-test.cpp)
target_link_libraries(payload-template-test PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME payload-template-test COMMAND $<TARGET_FILE:payload-template-test>)

# JobU CLI exit-code selector and normalized retry membership test
set(TARGET "cli-exit-policy-test")
add_executable(${TARGET} cli-exit-policy-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU CLI bounded output capture test
set(TARGET "cli-capture-test")
add_executable(${TARGET} cli-capture-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic owned attempt executor routing test
set(TARGET "attempt-executor-group-test")
add_executable(${TARGET}
    attempt-executor-group-test.cpp
    support/fake_attempt_executor.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU CLI attempt executor and deterministic fake-process test
set(TARGET "cli-attempt-executor-test")
add_executable(${TARGET}
    cli-attempt-executor-test.cpp
    support/fake_process_adapter.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu-cli Catch2::Catch2WithMain)
if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    target_sources(${TARGET} PRIVATE support/temporary_directory.cpp)
    target_compile_definitions(${TARGET} PRIVATE PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(${TARGET} process-test-helper)
endif()
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Test support test
set(TARGET "test-support-test")
add_executable(${TARGET}
    test-support-test.cpp
    support/fake_attempt_executor.cpp
    support/temporary_directory.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU backend-independent atomic scheduler dispatch test
set(TARGET "scheduler-dispatch-test")
add_executable(${TARGET}
    scheduler-dispatch-test.cpp
    support/fake_attempt_executor.cpp
    support/fake_database_driver.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic database API test
set(TARGET "db-api-test")
add_executable(${TARGET}
    db-api-test.cpp
    support/fake_database_driver.cpp
)
target_link_libraries(${TARGET} PRIVATE db Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic database query test
set(TARGET "db-query-test")
add_executable(${TARGET}
    db-query-test.cpp
    support/fake_database_driver.cpp
)
target_link_libraries(${TARGET} PRIVATE db Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic database transaction test
set(TARGET "db-transaction-test")
add_executable(${TARGET}
    db-transaction-test.cpp
    support/fake_database_driver.cpp
)
target_link_libraries(${TARGET} PRIVATE db Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

if(TARGET db-sqlite)
    # SQLite database integration test
    set(TARGET "db-sqlite-test")
    add_executable(${TARGET}
        db-sqlite-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE db-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # SQLite public header boundary test
    set(TARGET "db-sqlite-public-headers-test")
    add_executable(${TARGET} db-sqlite-public-headers-test.cpp)
    target_link_libraries(${TARGET} PRIVATE db-sqlite)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
endif()

if(TARGET jobu-sqlite)
    # JobU SQLite-backed transport-independent management RPC test
    set(TARGET "management-rpc-test")
    add_executable(${TARGET}
        management-rpc-test.cpp
        support/memory_io_device.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    add_executable(jobu-startup-inventory-test
        jobu-startup-inventory-test.cpp
        support/fake_database_driver.cpp
        support/fault_database_driver.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(jobu-startup-inventory-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME jobu-startup-inventory-test COMMAND $<TARGET_FILE:jobu-startup-inventory-test>)

    # JobU SQLite-backed idempotency, secret, and retention repository test
    set(TARGET "jobu-idempotency-secret-retention-test")
    add_executable(${TARGET}
        jobu-idempotency-secret-retention-test.cpp
        jobu-retention-lifetime-test.cpp
        support/fault_database_driver.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    add_executable(jobu-retention-service-test
        jobu-retention-service-test.cpp
        support/fault_database_driver.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(jobu-retention-service-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME jobu-retention-service-test COMMAND $<TARGET_FILE:jobu-retention-service-test>)

    foreach(TELEMETRY_TEST IN ITEMS jobu-wait-repository-test jobu-execution-telemetry-test)
        add_executable(${TELEMETRY_TEST}
            ${TELEMETRY_TEST}.cpp
            support/fault_database_driver.cpp
            support/recovery_fixture.cpp
            support/temporary_directory.cpp
        )
        target_link_libraries(${TELEMETRY_TEST} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
        add_test(NAME ${TELEMETRY_TEST} COMMAND $<TARGET_FILE:${TELEMETRY_TEST}>)
    endforeach()

    add_executable(jobu-management-telemetry-test
        jobu-management-telemetry-test.cpp support/fake_attempt_executor.cpp
        support/fault_database_driver.cpp support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(jobu-management-telemetry-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME jobu-management-telemetry-test COMMAND $<TARGET_FILE:jobu-management-telemetry-test>)

    add_executable(jobu-scheduler-telemetry-test
        jobu-scheduler-telemetry-test.cpp support/fake_attempt_executor.cpp
        support/fault_database_driver.cpp support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(jobu-scheduler-telemetry-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME jobu-scheduler-telemetry-test COMMAND $<TARGET_FILE:jobu-scheduler-telemetry-test>)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(jobu-scale-test
            jobu-scale-test.cpp support/jobu_scale_fixture.cpp support/fake_attempt_executor.cpp
            support/fault_database_driver.cpp support/recovery_fixture.cpp support/temporary_directory.cpp)
        target_link_libraries(jobu-scale-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
        add_test(NAME jobu-scale-test COMMAND $<TARGET_FILE:jobu-scale-test> "[scale]")
        set_tests_properties(jobu-scale-test PROPERTIES TIMEOUT 120)
    endif()

    add_executable(secret-service-test
        secret-service-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(secret-service-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME secret-service-test COMMAND $<TARGET_FILE:secret-service-test>)

    add_executable(secret-rpc-test
        secret-rpc-test.cpp support/memory_io_device.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(secret-rpc-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME secret-rpc-test COMMAND $<TARGET_FILE:secret-rpc-test>)

    add_executable(history-service-test
        history-service-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(history-service-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME history-service-test COMMAND $<TARGET_FILE:history-service-test>)

    add_executable(history-output-test
        history-output-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(history-output-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME history-output-test COMMAND $<TARGET_FILE:history-output-test>)

    add_executable(statistics-service-test
        statistics-service-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(statistics-service-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME statistics-service-test COMMAND $<TARGET_FILE:statistics-service-test>)

    # JobU SQLite-backed run, attempt, and output repository test
    set(TARGET "jobu-run-attempt-repository-test")
    add_executable(${TARGET}
        jobu-run-attempt-repository-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # Phase 7 persisted-state fixtures use the real schema and existing domain decoders.
    add_executable(recovery-fixture-test
        recovery-fixture-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-fixture-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-fixture-test COMMAND $<TARGET_FILE:recovery-fixture-test>)

    add_executable(jobu-job-lifecycle-test
        jobu-job-lifecycle-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(jobu-job-lifecycle-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME jobu-job-lifecycle-test COMMAND $<TARGET_FILE:jobu-job-lifecycle-test>)

    add_executable(recovery-repository-test
        recovery-repository-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-repository-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-repository-test COMMAND $<TARGET_FILE:recovery-repository-test>)

    add_executable(recovery-interruption-test
        recovery-interruption-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-interruption-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-interruption-test COMMAND $<TARGET_FILE:recovery-interruption-test>)

    # Recovery retry persistence and compatibility with normal dispatch.
    add_executable(recovery-retry-test
        recovery-retry-test.cpp
        support/recovery_fixture.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-retry-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-retry-test COMMAND $<TARGET_FILE:recovery-retry-test>)

    add_executable(recovery-repair-test
        recovery-repair-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-repair-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-repair-test COMMAND $<TARGET_FILE:recovery-repair-test>)

    add_executable(recovery-service-test-helper recovery-service-test-helper.cpp)
    target_link_libraries(recovery-service-test-helper PRIVATE jobu-sqlite)

    add_executable(recovery-service-test
        recovery-service-test.cpp
        support/recovery_fixture.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(recovery-service-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    target_compile_definitions(recovery-service-test PRIVATE
        RECOVERY_SERVICE_TEST_HELPER="$<TARGET_FILE:recovery-service-test-helper>")
    add_dependencies(recovery-service-test recovery-service-test-helper)
    add_test(NAME recovery-service-test COMMAND $<TARGET_FILE:recovery-service-test>)

    add_executable(recovery-transaction-fault-test
        recovery-transaction-fault-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(recovery-transaction-fault-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME recovery-transaction-fault-test COMMAND $<TARGET_FILE:recovery-transaction-fault-test>)

    add_executable(management-transaction-fault-test
        management-transaction-fault-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/temporary_directory.cpp)
    target_link_libraries(management-transaction-fault-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME management-transaction-fault-test COMMAND $<TARGET_FILE:management-transaction-fault-test>)

    # JobU SQLite-backed scheduler read repository test
    set(TARGET "scheduler-repository-test")
    add_executable(${TARGET}
        scheduler-repository-test.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite-backed deterministic scheduler core test
    set(TARGET "scheduler-core-test")
    add_executable(${TARGET}
        scheduler-core-test.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU dispatch/completion fault matrix using a forwarding driver over real SQLite.
    add_executable(scheduler-transaction-fault-test
        scheduler-transaction-fault-test.cpp support/fault_database_driver.cpp
        support/recovery_fixture.cpp support/fake_attempt_executor.cpp support/temporary_directory.cpp)
    target_link_libraries(scheduler-transaction-fault-test PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME scheduler-transaction-fault-test COMMAND $<TARGET_FILE:scheduler-transaction-fault-test>)

    # JobU SQLite-backed public scheduler EventLoop adapter test
    set(TARGET "scheduler-event-loop-test")
    add_executable(${TARGET}
        scheduler-event-loop-test.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite-backed deterministic scheduler integration test
    set(TARGET "scheduler-integration-test")
    add_executable(${TARGET}
        scheduler-integration-test.cpp
        support/fake_attempt_executor.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite-backed real HTTP scheduler integration test
    set(TARGET "http-scheduler-integration-test")
    add_executable(${TARGET}
        http-scheduler-integration-test.cpp
        support/http_test_server.cpp
        support/memory_io_device.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET}
        PRIVATE
            jobu-sqlite
            jobu-http
            net-http
            OpenSSL::SSL
            OpenSSL::Crypto
            Catch2::Catch2WithMain
    )
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # Mixed-runner scheduling through the real POSIX Process and HTTP executors.
    if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
        set(TARGET "cli-scheduler-integration-test")
        add_executable(${TARGET}
            cli-scheduler-integration-test.cpp
            support/http_test_server.cpp
            support/temporary_directory.cpp
        )
        target_link_libraries(${TARGET}
            PRIVATE
                jobu-sqlite
                jobu-cli
                jobu-http
                net-http
                SQLite3::SQLite3
                OpenSSL::SSL
                OpenSSL::Crypto
                Catch2::Catch2WithMain
        )
        target_compile_definitions(${TARGET} PRIVATE PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
        add_dependencies(${TARGET} process-test-helper)
        add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
        set_tests_properties(${TARGET} PROPERTIES TIMEOUT 60)
    endif()

    # JobU SQLite-backed queue management service test
    set(TARGET "jobu-queue-management-test")
    add_executable(${TARGET}
        jobu-queue-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite-backed job management service test
    set(TARGET "jobu-job-management-test")
    add_executable(${TARGET}
        jobu-job-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite-backed recurring create management test
    set(TARGET "jobu-cron-management-test")
    add_executable(${TARGET}
        jobu-cron-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite application schema integration test
    set(TARGET "jobu-sqlite-schema-test")
    add_executable(${TARGET}
        jobu-sqlite-schema-test.cpp
        support/fault_database_driver.cpp
        support/fake_database_driver.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

    # JobU SQLite public header boundary test
    set(TARGET "jobu-sqlite-public-headers-test")
    add_executable(${TARGET} jobu-sqlite-public-headers-test.cpp)
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
endif()

# Public header boundary test
set(TARGET "public-headers-test")
add_executable(${TARGET} public-headers-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU domain public headers must each compile as the first include.
foreach(JOBU_DOMAIN_HEADER IN ITEMS
        attempt
        attempt-executor
        attempt-executor-group
        attribute-registry
        cron
        execution-events
        execution-telemetry
        control-json
        control-rpc
        history
        history-json
        history-rpc
        history-service
        job
        management
        management-json
        management-rpc
        queue
        recovery
        retention
        retry-mode
        run
        schedule-input
        scheduler
        secret
        secret-json
        secret-rpc
        secret-service
        secret-provider
        statistics
        statistics-json
        statistics-rpc
        statistics-service
        system-info-rpc
        utc-timestamp
)
    set(TARGET "jobu-${JOBU_DOMAIN_HEADER}-public-header-test")
    add_executable(${TARGET} "${TARGET}.cpp")
    target_link_libraries(${TARGET} PRIVATE jobu)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
endforeach()

# JobU HTTP attempt executor public header must compile as the first include.
set(TARGET "jobu-http-public-header-test")
add_executable(${TARGET} jobu-http-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu-http)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU CLI attempt executor public header must compile as the first include.
set(TARGET "jobu-cli-public-header-test")
add_executable(${TARGET} jobu-cli-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu-cli)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# RPC public header boundary test
set(TARGET "rpc-public-headers-test")
add_executable(${TARGET} rpc-public-headers-test.cpp)
target_link_libraries(${TARGET} PRIVATE rpc)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Core JSON public header boundary test
set(TARGET "core-json-public-header-test")
add_executable(${TARGET} core-json-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE core)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Core text validation public header and behavior tests
set(TARGET "core-text-validation-public-header-test")
add_executable(${TARGET} core-text-validation-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE core)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

set(TARGET "text-validation-test")
add_executable(${TARGET} text-validation-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# EventLoop public header must compile as the first include.
set(TARGET "core-event-loop-public-header-test")
add_executable(${TARGET} core-event-loop-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE core)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Net public header boundary test
set(TARGET "net-public-headers-test")
add_executable(${TARGET} net-public-headers-test.cpp)
target_link_libraries(${TARGET} PRIVATE net)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic HTTP client public header must compile as the first include.
set(TARGET "net-http-client-public-header-test")
add_executable(${TARGET} net-http-client-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE net)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# System HTTP client public header must compile as the first include.
set(TARGET "net-http-public-header-test")
add_executable(${TARGET} net-http-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE net-http)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# HTTP URL validation public header and behavior tests
set(TARGET "net-http-url-validation-public-header-test")
add_executable(${TARGET} net-http-url-validation-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE net-http)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

set(TARGET "net-http-url-validation-test")
add_executable(${TARGET} net-http-url-validation-test.cpp)
target_link_libraries(${TARGET} PRIVATE net-http Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JSON codec test
set(TARGET "json-test")
add_executable(${TARGET} json-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# RPC stream framing test
set(TARGET "rpc-framing-test")
add_executable(${TARGET} rpc-framing-test.cpp)
target_link_libraries(${TARGET} PRIVATE rpc Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JSON-RPC protocol test
set(TARGET "rpc-protocol-test")
add_executable(${TARGET} rpc-protocol-test.cpp)
target_link_libraries(${TARGET} PRIVATE rpc Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Transport-independent RPC server test
set(TARGET "rpc-server-test")
add_executable(${TARGET}
    rpc-server-test.cpp
    support/memory_io_device.cpp
)
target_link_libraries(${TARGET} PRIVATE rpc Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Transport-independent RPC client test
set(TARGET "rpc-client-test")
add_executable(${TARGET}
    rpc-client-test.cpp
    support/memory_io_device.cpp
)
target_link_libraries(${TARGET} PRIVATE rpc Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Typed JobU control client over the in-memory RPC transport.
set(TARGET "jobu-control-client-test")
add_executable(${TARGET}
    jobu-control-client-test.cpp
    support/memory_io_device.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu-client Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Complete typed method coverage over the in-memory RPC transport.
set(TARGET "jobu-control-client-methods-test")
add_executable(${TARGET}
    jobu-control-client-methods-test.cpp
    support/memory_io_device.cpp
)
target_link_libraries(${TARGET} PRIVATE jobu-client Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Public client header remains usable without private headers or concrete backend targets.
set(TARGET "jobu-control-client-public-header-test")
add_executable(${TARGET} jobu-control-client-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE jobu-client)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Byte buffer test
set(TARGET "byte-buffer-test")
add_executable(${TARGET} byte-buffer-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Time source test
set(TARGET "time-source-test")
add_executable(${TARGET} time-source-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# UUID test
set(TARGET "uuid-test")
add_executable(${TARGET} uuid-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Result test
set(TARGET "result-test")
add_executable(${TARGET} result-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# JobU executable smoke tests
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET jobud)
    add_executable(jobud-endpoint-test jobud-endpoint-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobud-endpoint-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
    add_test(NAME jobud-endpoint-test COMMAND $<TARGET_FILE:jobud-endpoint-test>)

    add_executable(jobud-endpoint-test-helper jobud-endpoint-test-helper.cpp)
    target_link_libraries(jobud-endpoint-test-helper PRIVATE net)
    add_executable(jobud-endpoint-integration-test jobud-endpoint-integration-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobud-endpoint-integration-test PRIVATE jobud-runtime jobu-sqlite Catch2::Catch2WithMain)
    target_compile_definitions(jobud-endpoint-integration-test PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUD_ENDPOINT_TEST_HELPER="$<TARGET_FILE:jobud-endpoint-test-helper>")
    add_dependencies(jobud-endpoint-integration-test jobud jobud-endpoint-test-helper)
    add_test(NAME jobud-endpoint-integration-test COMMAND $<TARGET_FILE:jobud-endpoint-integration-test>)
    set_tests_properties(jobud-endpoint-integration-test PROPERTIES TIMEOUT 90)

    add_executable(jobud-runtime-paths-test jobud-runtime-paths-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobud-runtime-paths-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
    add_test(NAME jobud-runtime-paths-test COMMAND $<TARGET_FILE:jobud-runtime-paths-test>)

    add_executable(jobud-privileges-test jobud-privileges-test.cpp)
    target_link_libraries(jobud-privileges-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
    add_test(NAME jobud-privileges-test COMMAND $<TARGET_FILE:jobud-privileges-test>)

    add_executable(jobud-identity-test-helper jobud-identity-test-helper.cpp)
    target_link_libraries(jobud-identity-test-helper PRIVATE jobud-runtime)
    add_executable(jobud-identity-integration-test jobud-identity-integration-test.cpp
        support/temporary_directory.cpp)
    target_link_libraries(jobud-identity-integration-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
    target_compile_definitions(jobud-identity-integration-test PRIVATE
        JOBUD_IDENTITY_TEST_HELPER="$<TARGET_FILE:jobud-identity-test-helper>"
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>")
    add_dependencies(jobud-identity-integration-test jobud-identity-test-helper jobud)
    add_test(NAME jobud-identity-integration-test COMMAND $<TARGET_FILE:jobud-identity-integration-test>)
    set_tests_properties(jobud-identity-integration-test PROPERTIES TIMEOUT 60)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND TARGET jobud)
    add_executable(jobud-macos-startup-test jobud-macos-startup-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobud-macos-startup-test PRIVATE core Catch2::Catch2WithMain)
    target_compile_definitions(jobud-macos-startup-test PRIVATE JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>")
    add_dependencies(jobud-macos-startup-test jobud)
    add_test(NAME jobud-macos-startup-test COMMAND $<TARGET_FILE:jobud-macos-startup-test>)
    set_tests_properties(jobud-macos-startup-test PROPERTIES TIMEOUT 30 ENVIRONMENT "TMPDIR=/tmp")
endif()

if(TARGET jobud-signal)
    # Compile the same relay with deterministic handler checkpoints only in this isolated helper.
    # The production jobud-signal library contains neither hooks nor runtime test switches.
    add_executable(jobud-signal-test-helper
        jobud-signal-test-helper.cpp
        ../src/jobud/shutdown_signal_posix.cpp
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_sources(jobud-signal-test-helper PRIVATE ../src/jobud/shutdown_signal_pipe_macos.cpp)
    else()
        target_sources(jobud-signal-test-helper PRIVATE ../src/jobud/shutdown_signal_pipe_linux.cpp)
    endif()
    target_compile_definitions(jobud-signal-test-helper PRIVATE JOBUD_SIGNAL_TESTING
        JOBUD_SIGNAL_TEST_HELPER="$<TARGET_FILE:jobud-signal-test-helper>")
    target_include_directories(jobud-signal-test-helper PRIVATE ../src/jobud)
    target_link_libraries(jobud-signal-test-helper PRIVATE core Catch2::Catch2)
    add_executable(jobud-signal-test jobud-signal-test.cpp)
    target_link_libraries(jobud-signal-test PRIVATE core Catch2::Catch2WithMain)
    target_compile_definitions(jobud-signal-test PRIVATE
        JOBUD_SIGNAL_TEST_HELPER="$<TARGET_FILE:jobud-signal-test-helper>")
    add_dependencies(jobud-signal-test jobud-signal-test-helper)
    add_test(NAME jobud-signal-test COMMAND $<TARGET_FILE:jobud-signal-test>)
    set_tests_properties(jobud-signal-test PROPERTIES TIMEOUT 60)
endif()

if(TARGET jobud)
    if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
        add_executable(jobud-path-diagnostic-test jobud-path-diagnostic-test.cpp)
        target_link_libraries(jobud-path-diagnostic-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
        add_test(NAME jobud-path-diagnostic-test COMMAND $<TARGET_FILE:jobud-path-diagnostic-test>)

        add_executable(jobud-runtime-test
            jobud-runtime-test.cpp
            support/fault_database_driver.cpp
            support/fake_http_client.cpp
            support/memory_io_device.cpp
            support/recovery_fixture.cpp
            support/temporary_directory.cpp
        )
        target_link_libraries(jobud-runtime-test PRIVATE jobud-runtime jobu-sqlite jobu-http jobu-version-private
            Catch2::Catch2WithMain)
        add_test(NAME jobud-runtime-test COMMAND $<TARGET_FILE:jobud-runtime-test>)
        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            # The default macOS temporary directory can exceed the Unix socket path limit.
            set_tests_properties(jobud-runtime-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
        endif()
        add_executable(jobud-startup-test
            jobud-startup-test.cpp
            ../src/jobud/composition_priv.cpp
            support/fake_http_client.cpp
            support/temporary_directory.cpp
        )
        target_include_directories(jobud-startup-test PRIVATE ../src/jobud)
        target_link_libraries(jobud-startup-test PRIVATE jobud-runtime jobu-sqlite jobu-http jobu-cli Catch2::Catch2WithMain)
        add_test(NAME jobud-startup-test COMMAND $<TARGET_FILE:jobud-startup-test>)
        set_tests_properties(jobud-startup-test PROPERTIES TIMEOUT 30)

        add_executable(jobud-configuration-test jobud-configuration-test.cpp support/temporary_directory.cpp)
        target_link_libraries(jobud-configuration-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
        add_test(NAME jobud-configuration-test COMMAND $<TARGET_FILE:jobud-configuration-test>)

        add_executable(jobud-config-example-test jobud-config-example-test.cpp)
        target_link_libraries(jobud-config-example-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
        target_compile_definitions(jobud-config-example-test PRIVATE JOBUD_CONFIG_EXAMPLE="${JOBU_CONFIG_EXAMPLE}")
        add_test(NAME jobud-config-example-test COMMAND $<TARGET_FILE:jobud-config-example-test>)

        add_executable(jobud-logger-test jobud-logger-test.cpp)
        target_link_libraries(jobud-logger-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
        add_test(NAME jobud-logger-test COMMAND $<TARGET_FILE:jobud-logger-test>)
        set_tests_properties(jobud-logger-test PROPERTIES TIMEOUT 30)

        add_executable(jobud-execution-logging-test jobud-execution-logging-test.cpp)
        target_link_libraries(jobud-execution-logging-test PRIVATE jobud-runtime Catch2::Catch2WithMain)
        add_test(NAME jobud-execution-logging-test COMMAND $<TARGET_FILE:jobud-execution-logging-test>)
        set_tests_properties(jobud-execution-logging-test PROPERTIES TIMEOUT 30)
    endif()
    add_test(NAME jobud-version COMMAND $<TARGET_FILE:jobud> --version --config /missing/jobud.ini
        --run-as-user jobud-stage93-no-such-account)
    add_test(NAME jobud-help COMMAND $<TARGET_FILE:jobud> --help --config /missing/jobud.ini)
    add_test(NAME jobud-check-defaults COMMAND $<TARGET_FILE:jobud> --check-config --no-config)
    add_test(NAME jobud-check-config-local COMMAND ${CMAKE_COMMAND}
        -DJOBUD_EXECUTABLE=$<TARGET_FILE:jobud>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/jobud-check-config.cmake)
    add_test(NAME jobud-invalid-option COMMAND $<TARGET_FILE:jobud> --unknown)
    add_test(NAME jobud-conflicting-config COMMAND $<TARGET_FILE:jobud> --config /missing/jobud.ini --no-config)
    set_tests_properties(jobud-invalid-option jobud-conflicting-config PROPERTIES
        WILL_FAIL TRUE
    )
endif()

add_test(NAME jobuctl-version COMMAND $<TARGET_FILE:jobuctl> --version)
add_test(NAME jobuctl-usage COMMAND $<TARGET_FILE:jobuctl>)

add_executable(jobuctl-command-line-test jobuctl-command-line-test.cpp support/temporary_directory.cpp)
target_link_libraries(jobuctl-command-line-test PRIVATE jobuctl-private jobu-paths-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-command-line-test COMMAND $<TARGET_FILE:jobuctl-command-line-test>)

add_executable(jobuctl-output-test jobuctl-output-test.cpp)
target_link_libraries(jobuctl-output-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-output-test COMMAND $<TARGET_FILE:jobuctl-output-test>)

add_executable(jobuctl-run-inspection-test jobuctl-run-inspection-test.cpp)
target_link_libraries(jobuctl-run-inspection-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-run-inspection-test COMMAND $<TARGET_FILE:jobuctl-run-inspection-test>)

add_executable(jobuctl-job-edit-test jobuctl-job-edit-test.cpp)
target_link_libraries(jobuctl-job-edit-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-job-edit-test COMMAND $<TARGET_FILE:jobuctl-job-edit-test>)

add_executable(jobuctl-queue-edit-test jobuctl-queue-edit-test.cpp)
target_link_libraries(jobuctl-queue-edit-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-queue-edit-test COMMAND $<TARGET_FILE:jobuctl-queue-edit-test>)

add_executable(core-command-argv-test core-command-argv-test.cpp)
target_link_libraries(core-command-argv-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME core-command-argv-test COMMAND $<TARGET_FILE:core-command-argv-test>)

add_executable(jobuctl-command-argv-test jobuctl-command-argv-test.cpp)
target_link_libraries(jobuctl-command-argv-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-command-argv-test COMMAND $<TARGET_FILE:jobuctl-command-argv-test>)

add_executable(jobuctl-editor-command-test jobuctl-editor-command-test.cpp)
target_link_libraries(jobuctl-editor-command-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
add_test(NAME jobuctl-editor-command-test COMMAND $<TARGET_FILE:jobuctl-editor-command-test>)

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    if(JB_BUILD_SQLITE_DRIVER)
        add_executable(jobuctl-queue-edit-workflow-test
            jobuctl-queue-edit-workflow-test.cpp
            support/memory_io_device.cpp
            support/fake_attempt_executor.cpp
            support/temporary_directory.cpp)
        target_link_libraries(jobuctl-queue-edit-workflow-test PRIVATE jobuctl-private jobu-sqlite Catch2::Catch2WithMain)
        add_test(NAME jobuctl-queue-edit-workflow-test COMMAND $<TARGET_FILE:jobuctl-queue-edit-workflow-test>)
        set_tests_properties(jobuctl-queue-edit-workflow-test PROPERTIES TIMEOUT 60)
        if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
            set_tests_properties(jobuctl-queue-edit-workflow-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
        endif()

        add_executable(jobuctl-job-edit-workflow-test jobuctl-job-edit-workflow-test.cpp support/temporary_directory.cpp)
        target_link_libraries(jobuctl-job-edit-workflow-test PRIVATE jobuctl-private jobu-sqlite Catch2::Catch2WithMain)
        add_test(NAME jobuctl-job-edit-workflow-test COMMAND $<TARGET_FILE:jobuctl-job-edit-workflow-test>)
        set_tests_properties(jobuctl-job-edit-workflow-test PROPERTIES TIMEOUT 60)
        if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
            set_tests_properties(jobuctl-job-edit-workflow-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
        endif()
    endif()

    add_executable(jobuctl-editor-posix-test jobuctl-editor-posix-test.cpp)
    target_link_libraries(jobuctl-editor-posix-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
    add_test(NAME jobuctl-editor-posix-test COMMAND $<TARGET_FILE:jobuctl-editor-posix-test>)
    set_tests_properties(jobuctl-editor-posix-test PROPERTIES TIMEOUT 30)

    add_executable(jobuctl-job-edit-files-test jobuctl-job-edit-files-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobuctl-job-edit-files-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
    add_test(NAME jobuctl-job-edit-files-test COMMAND $<TARGET_FILE:jobuctl-job-edit-files-test>)
    set_tests_properties(jobuctl-job-edit-files-test PROPERTIES TIMEOUT 30)

    add_executable(jobuctl-help-test jobuctl-help-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobuctl-help-test PRIVATE core jobu-paths-private Catch2::Catch2WithMain)
    target_compile_definitions(jobuctl-help-test PRIVATE JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>")
    add_dependencies(jobuctl-help-test jobuctl)
    add_test(NAME jobuctl-help-test COMMAND $<TARGET_FILE:jobuctl-help-test>)
    set_tests_properties(jobuctl-help-test PROPERTIES TIMEOUT 60)

    add_executable(jobuctl-session-test jobuctl-session-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobuctl-session-test PRIVATE jobu Catch2::Catch2WithMain)
    target_compile_definitions(jobuctl-session-test PRIVATE JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>")
    add_dependencies(jobuctl-session-test jobuctl)
    add_test(NAME jobuctl-session-test COMMAND $<TARGET_FILE:jobuctl-session-test>)
    set_tests_properties(jobuctl-session-test PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(jobuctl-session-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # Direct capture/runner tests own their Application scope; the scripted peer runs on a separate EventThread.
    add_executable(jobuctl-run-session-test jobuctl-run-session-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobuctl-run-session-test PRIVATE jobuctl-private Catch2::Catch2WithMain)
    add_test(NAME jobuctl-run-session-test COMMAND $<TARGET_FILE:jobuctl-run-session-test>)
    set_tests_properties(jobuctl-run-session-test PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(jobuctl-run-session-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # The real client talks to a controlled local peer through the native Process backend.
    add_executable(jobuctl-cli-creation-test jobuctl-cli-creation-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobuctl-cli-creation-test PRIVATE jobu Catch2::Catch2WithMain)
    target_compile_definitions(jobuctl-cli-creation-test PRIVATE JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>")
    add_dependencies(jobuctl-cli-creation-test jobuctl)
    add_test(NAME jobuctl-cli-creation-test COMMAND $<TARGET_FILE:jobuctl-cli-creation-test>)
    set_tests_properties(jobuctl-cli-creation-test PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        # The default macOS temporary directory can exceed the Unix socket path limit.
        set_tests_properties(jobuctl-cli-creation-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

# Signal test
set(TARGET "signal-test")
add_executable(${TARGET} signal-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Application test
set(TARGET "application-test")
add_executable(${TARGET} application-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Command line parser test
set(TARGET "command-line-parser-test")
add_executable(${TARGET} command-line-parser-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Threaded event loop test
set(TARGET "event-thread-test")
add_executable(${TARGET} event-thread-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Shared data test
set(TARGET "shared-data-test")
add_executable(${TARGET} shared-data-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

add_executable(scope-exit-test scope-exit-test.cpp)
target_link_libraries(scope-exit-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME scope-exit-test COMMAND scope-exit-test)

# Enum bitmask test
set(TARGET "enum-bitmask-test")
add_executable(${TARGET} enum-bitmask-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Event loop test
set(TARGET "event-loop-test")
add_executable(${TARGET} event-loop-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Host-owned scoped loops and bounded waits, without an Application singleton.
add_executable(scoped-event-loop-test scoped-event-loop-test.cpp)
target_link_libraries(scoped-event-loop-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME scoped-event-loop-test COMMAND $<TARGET_FILE:scoped-event-loop-test>)
set_tests_properties(scoped-event-loop-test PROPERTIES TIMEOUT 30)

add_executable(core-scoped-event-loop-public-header-test core-scoped-event-loop-public-header-test.cpp)
target_link_libraries(core-scoped-event-loop-public-header-test PRIVATE core)
add_test(NAME core-scoped-event-loop-public-header-test COMMAND $<TARGET_FILE:core-scoped-event-loop-public-header-test>)

# Private child-exit watch tests, including real pidfds on Linux
add_executable(event-loop-process-watch-test event-loop-process-watch-test.cpp)
target_link_libraries(event-loop-process-watch-test PRIVATE core Catch2::Catch2WithMain)
add_test(NAME event-loop-process-watch-test COMMAND $<TARGET_FILE:event-loop-process-watch-test>)
set_tests_properties(event-loop-process-watch-test PROPERTIES TIMEOUT 30)

# Kqueue backend transition test
set(TARGET "kqueue-backend-test")
add_executable(${TARGET} kqueue-backend-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Event test
set(TARGET "event-test")
add_executable(${TARGET} event-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Timer test
set(TARGET "timer-test")
add_executable(${TARGET} timer-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Logging test
set(TARGET "logging-test")
add_executable(${TARGET} logging-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
set_tests_properties(${TARGET} PROPERTIES TIMEOUT 30)

# Logging public header must compile as the first include with only Core's usage requirements.
set(TARGET "core-logging-public-header-test")
add_executable(${TARGET} core-logging-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE core)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# INI file test
set(TARGET "ini-file-test")
add_executable(${TARGET} ini-file-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# INI public header must compile as the first include.
set(TARGET "core-ini-file-public-header-test")
add_executable(${TARGET} core-ini-file-public-header-test.cpp)
target_link_libraries(${TARGET} PRIVATE core)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Utils test
set(TARGET "utils-test")
add_executable(${TARGET} utils-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# IODevice test
set(TARGET "io-device-test")
add_executable(${TARGET} io-device-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# File test
set(TARGET "file-test")
add_executable(${TARGET} file-test.cpp)
target_link_libraries(${TARGET} PRIVATE core Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# TCP socket test
set(TARGET "tcp-socket-test")
add_executable(${TARGET} tcp-socket-test.cpp)
target_link_libraries(${TARGET} PRIVATE net Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic asynchronous HTTP client contract and validation test
set(TARGET "http-client-contract-test")
add_executable(${TARGET} http-client-contract-test.cpp)
target_link_libraries(${TARGET} PRIVATE net Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# Generic bounded HTTP capture primitive test
set(TARGET "http-capture-buffer-test")
add_executable(${TARGET} http-capture-buffer-test.cpp)
target_link_libraries(${TARGET} PRIVATE net Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

# System HTTP client options and runtime preflight test
set(TARGET "system-http-client-test")
add_executable(${TARGET}
    system-http-client-test.cpp
    support/http_test_server.cpp
    support/temporary_directory.cpp
)
target_link_libraries(${TARGET} PRIVATE net-http OpenSSL::SSL OpenSSL::Crypto Catch2::Catch2WithMain)
add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    # Platform local socket test
    set(TARGET "local-socket-test")
    add_executable(${TARGET}
        local-socket-test.cpp
        support/temporary_directory.cpp
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(${TARGET} PRIVATE _GNU_SOURCE)
    endif()
    target_link_libraries(${TARGET} PRIVATE net Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # Platform local server test
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # The production net library contains no syscall hooks. This isolated build checks pre-listen failures.
        add_executable(local-server-setup-test local-server-setup-test.cpp
            ../src/net/local_server_linux.cpp support/temporary_directory.cpp)
        target_compile_definitions(local-server-setup-test PRIVATE JB_LOCAL_SERVER_TESTING)
        target_include_directories(local-server-setup-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
        target_link_libraries(local-server-setup-test PRIVATE net Catch2::Catch2WithMain)
        add_test(NAME local-server-setup-test COMMAND $<TARGET_FILE:local-server-setup-test>)
    endif()

    set(TARGET "local-server-test")
    add_executable(${TARGET}
        local-server-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE net Catch2::Catch2WithMain)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

endif()

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    # Platform local RPC integration test
    set(TARGET "local-rpc-test")
    add_executable(${TARGET}
        local-rpc-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET}
        PRIVATE
            net
            rpc
            Catch2::Catch2WithMain
    )
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

endif()

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    add_executable(jobu-client-embedding-test jobu-client-embedding-test.cpp support/temporary_directory.cpp)
    target_link_libraries(jobu-client-embedding-test PRIVATE jobu-client Catch2::Catch2WithMain)
    target_compile_definitions(jobu-client-embedding-test PRIVATE JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>")
    add_dependencies(jobu-client-embedding-test jobud)
    add_test(NAME jobu-client-embedding-test COMMAND $<TARGET_FILE:jobu-client-embedding-test>)
    set_tests_properties(jobu-client-embedding-test PROPERTIES TIMEOUT 90)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set_tests_properties(jobu-client-embedding-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    # Platform foreground daemon database bootstrap and job control executable integration test
    set(TARGET "jobuctl-system-info-test")
    add_executable(${TARGET}
        jobuctl-system-info-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE db-sqlite jobu-version-private)
    add_dependencies(${TARGET} jobud jobuctl)
    add_test(NAME ${TARGET}
        COMMAND $<TARGET_FILE:${TARGET}> $<TARGET_FILE:jobud> $<TARGET_FILE:jobuctl> ${PROJECT_VERSION}
    )
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 40)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    # Platform queue management executable lifecycle and restart integration test
    set(TARGET "jobuctl-queue-management-test")
    add_executable(${TARGET}
        jobuctl-queue-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE core)
    add_dependencies(${TARGET} jobud jobuctl)
    add_test(NAME ${TARGET}
        COMMAND $<TARGET_FILE:${TARGET}> $<TARGET_FILE:jobud> $<TARGET_FILE:jobuctl>
    )
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # Platform job management executable lifecycle, restart, and persistence integration test
    set(TARGET "jobuctl-job-management-test")
    add_executable(${TARGET}
        jobuctl-job-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE db-sqlite)
    add_dependencies(${TARGET} jobud jobuctl)
    add_test(NAME ${TARGET}
        COMMAND $<TARGET_FILE:${TARGET}> $<TARGET_FILE:jobud> $<TARGET_FILE:jobuctl>
    )
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 90)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # Real-daemon secret administration and raw-byte CLI input.
    set(TARGET "jobuctl-secret-management-test")
    add_executable(${TARGET}
        jobuctl-secret-management-test.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobu-sqlite Catch2::Catch2WithMain)
    target_compile_definitions(${TARGET} PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>")
    add_dependencies(${TARGET} jobud jobuctl)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    # Real-daemon CLI statistics, cron preview, and method coverage.
    set(TARGET "jobuctl-statistics-schedule-test")
    add_executable(${TARGET}
        jobuctl-statistics-schedule-test.cpp
        support/recovery_fixture.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE jobuctl-private jobu-sqlite Catch2::Catch2WithMain)
    target_compile_definitions(${TARGET} PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>")
    add_dependencies(${TARGET} jobud jobuctl)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()

    if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
        # Platform daemon HTTP scheduling, management wakeup, and durable output integration test
        find_package(SQLite3 REQUIRED)
        if(NOT TARGET SQLite3::SQLite3)
            add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
        endif()
        set(TARGET "jobud-http-integration-test")
        add_executable(${TARGET}
            jobud-http-integration-test.cpp
            support/http_test_server.cpp
            support/temporary_directory.cpp
        )
        target_link_libraries(${TARGET}
            PRIVATE
                core
                SQLite3::SQLite3
                OpenSSL::SSL
                OpenSSL::Crypto
        )
        add_dependencies(${TARGET} jobud jobuctl)
        add_test(NAME ${TARGET}
            COMMAND $<TARGET_FILE:${TARGET}> $<TARGET_FILE:jobud> $<TARGET_FILE:jobuctl>
        )
        set_tests_properties(${TARGET} PROPERTIES TIMEOUT 60)
        if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
            set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
        endif()
    endif()
endif()

# Native daemon crash/restart evidence with committed SQLite state assertions.
if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    add_executable(jobud-recovery-integration-test
        jobud-recovery-integration-test.cpp
        support/recovery_fixture.cpp
        support/http_test_server.cpp
        support/temporary_directory.cpp)
    target_link_libraries(jobud-recovery-integration-test PRIVATE
        jobu-sqlite net rpc jobu-version-private OpenSSL::SSL OpenSSL::Crypto Catch2::Catch2WithMain)
    target_compile_definitions(jobud-recovery-integration-test PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>"
        PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(jobud-recovery-integration-test jobud jobuctl process-test-helper)
    add_test(NAME jobud-recovery-integration-test COMMAND $<TARGET_FILE:jobud-recovery-integration-test>)
    set_tests_properties(jobud-recovery-integration-test PROPERTIES TIMEOUT 120)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set_tests_properties(jobud-recovery-integration-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

# Native immediate shutdown evidence with mixed HTTP and CLI work.
if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    add_executable(jobud-shutdown-test-helper
        jobud-shutdown-test-helper.cpp
        support/shutdown_fixture.cpp
        support/recovery_fixture.cpp
        support/http_test_server.cpp
        support/fault_database_driver.cpp
        support/memory_io_device.cpp
        support/temporary_directory.cpp)
    target_link_libraries(jobud-shutdown-test-helper PRIVATE
        jobud-runtime jobu-sqlite jobu-http jobu-cli net-http OpenSSL::SSL OpenSSL::Crypto Catch2::Catch2WithMain)
    target_compile_definitions(jobud-shutdown-test-helper PRIVATE
        PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(jobud-shutdown-test-helper process-test-helper)

    add_executable(jobud-shutdown-integration-test
        jobud-shutdown-integration-test.cpp
        support/shutdown_fixture.cpp
        support/recovery_fixture.cpp
        support/http_test_server.cpp
        support/temporary_directory.cpp)
    target_link_libraries(jobud-shutdown-integration-test PRIVATE
        jobu-sqlite net rpc OpenSSL::SSL OpenSSL::Crypto Catch2::Catch2WithMain)
    target_compile_definitions(jobud-shutdown-integration-test PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUD_SHUTDOWN_TEST_HELPER="$<TARGET_FILE:jobud-shutdown-test-helper>"
        PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(jobud-shutdown-integration-test jobud jobud-shutdown-test-helper process-test-helper)
    add_test(NAME jobud-shutdown-integration-test COMMAND $<TARGET_FILE:jobud-shutdown-integration-test>)
    set_tests_properties(jobud-shutdown-integration-test PROPERTIES TIMEOUT 120)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set_tests_properties(jobud-shutdown-integration-test PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

# Real POSIX daemon CLI execution; the root override requires an explicit isolated-test opt-in.
if(CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin" AND TARGET jobud)
    set(TARGET "jobud-cli-integration-test")
    add_executable(${TARGET}
        jobud-cli-integration-test.cpp
        support/http_test_server.cpp
        support/temporary_directory.cpp
    )
    target_link_libraries(${TARGET} PRIVATE net rpc SQLite3::SQLite3 jobu-version-private
        OpenSSL::SSL OpenSSL::Crypto Catch2::Catch2WithMain)
    target_compile_definitions(${TARGET} PRIVATE
        JOBUD_EXECUTABLE="$<TARGET_FILE:jobud>"
        JOBUCTL_EXECUTABLE="$<TARGET_FILE:jobuctl>"
        PROCESS_TEST_HELPER="$<TARGET_FILE:process-test-helper>")
    add_dependencies(${TARGET} jobud jobuctl process-test-helper)
    add_test(NAME ${TARGET} COMMAND $<TARGET_FILE:${TARGET}>)
    set_tests_properties(${TARGET} PROPERTIES TIMEOUT 90)
    if(CMAKE_SYSTEM_NAME MATCHES "Darwin")
        set_tests_properties(${TARGET} PROPERTIES ENVIRONMENT "TMPDIR=/tmp")
    endif()
endif()

# Mark the distribution tests with a label for selective execution.
foreach(name IN ITEMS
    jobu-install-test
    jobu-fresh-install-test
    jobu-sdk-test
    jobu-package-test)
    if(TEST ${name})
        set_tests_properties(${name} PROPERTIES LABELS distribution)
    endif()
endforeach()
