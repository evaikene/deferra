if(NOT DEFINED JOBUD_EXECUTABLE)
    message(FATAL_ERROR "jobud is required")
endif()

# A root CI process cannot trust runner-owned checkout parents. Atomically create
# this process's private leaf beneath the shared temporary directory instead.
execute_process(
    COMMAND mktemp -d /tmp/jobud-check-config.XXXXXX
    RESULT_VARIABLE temporary_status
    OUTPUT_VARIABLE test_directory
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_VARIABLE temporary_error
)
if(NOT temporary_status EQUAL 0 OR test_directory STREQUAL "")
    message(FATAL_ERROR "private config directory creation failed: ${temporary_status} ${temporary_error}")
endif()
# Match the daemon's physical working directory when /tmp is a symlink.
file(REAL_PATH "${test_directory}" test_directory)
file(CHMOD "${test_directory}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
set(config_file "${test_directory}/jobud.ini")
set(database_file "${test_directory}/unused.sqlite")
set(socket_file "${test_directory}/unused.sock")
file(WRITE "${config_file}"
    "database.path = ${database_file}\nsocket.path = ${socket_file}\ncli.concurrency = 3\n")

execute_process(
    COMMAND "${JOBUD_EXECUTABLE}" --check-config --config jobud.ini
    WORKING_DIRECTORY "${test_directory}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
)

set(diagnostic_failures "")
set(unknown_text "# Comment\n\nunknown.option = secret-value\n")
set(unknown_error "jobud: ${config_file}:3: Unknown configuration setting (jobud.config.unknown_key)\n")
set(boolean_text "# Comment\ncli.allow_root = fals\n")
set(boolean_error "jobud: ${config_file}:2: Invalid value for 'cli.allow_root' (jobud.config.invalid)\n")
set(account_text "# Comment\ndaemon.run_as_user = jobud-no-such-account\n")
set(account_error "jobud: ${config_file}:2: Invalid configuration setting 'daemon.run_as_user' (jobud.config.invalid)\n")
set(override_text "${account_text}")
set(override_arguments --run-as-user jobud-no-such-override-account)
set(override_error "jobud: Invalid command-line setting '--run-as-user' (jobud.config.invalid)\n")

foreach(case IN ITEMS unknown boolean account override)
    file(WRITE "${config_file}" "${${case}_text}")
    execute_process(
        COMMAND "${JOBUD_EXECUTABLE}" --check-config --config jobud.ini ${${case}_arguments}
        WORKING_DIRECTORY "${test_directory}"
        RESULT_VARIABLE invalid_status
        OUTPUT_VARIABLE invalid_output
        ERROR_VARIABLE invalid_error
    )
    if(NOT invalid_status EQUAL 2 OR NOT invalid_output STREQUAL "" OR NOT invalid_error STREQUAL "${${case}_error}")
        string(APPEND diagnostic_failures "${case}: ${invalid_status} ${invalid_error}\n")
    endif()
endforeach()

# Inspect before cleanup so a failed check still reports any unintended resources.
set(created_resources FALSE)
if(EXISTS "${database_file}" OR EXISTS "${socket_file}")
    set(created_resources TRUE)
endif()
file(REMOVE_RECURSE "${test_directory}")
if(EXISTS "${test_directory}")
    message(FATAL_ERROR "private config directory cleanup failed")
endif()

if(NOT status EQUAL 0 OR NOT output MATCHES "Configuration valid:" OR NOT error STREQUAL "")
    message(FATAL_ERROR "local config check failed: ${status} ${error}")
endif()
if(NOT diagnostic_failures STREQUAL "")
    message(FATAL_ERROR "Unexpected config diagnostics:\n${diagnostic_failures}")
endif()
if(created_resources)
    message(FATAL_ERROR "local config check created daemon resources")
endif()
