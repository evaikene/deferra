set(TARGET core)

message("** Setting up ${TARGET}")

# Find {fmt}
find_package(fmt CONFIG REQUIRED)
find_package(nlohmann_json 3.9.0 CONFIG REQUIRED)
set_property(GLOBAL PROPERTY JOBU_FMT_VERSION "${fmt_VERSION}")
set_property(GLOBAL PROPERTY JOBU_JSON_VERSION "${nlohmann_json_VERSION}")

# Public headers exposed to library users
set(HDRS
    application.hpp
    byte_buffer.hpp
    command_argv.hpp
    command_line_parser.hpp
    connection.hpp
    error.hpp
    enum_bitmask.hpp
    event.hpp
    event_loop.hpp
    event_loop_types.hpp
    event_thread.hpp
    file.hpp
    ini_file.hpp
    io_device.hpp
    json.hpp
    logging.hpp
    object.hpp
    process.hpp
    result.hpp
    scope_exit.hpp
    scoped_event_loop.hpp
    shared_data.hpp
    signal.hpp
    timer.hpp
    text_validation.hpp
    time_source.hpp
    utils.hpp
    uuid.hpp
)

# Implementation headers; selected inline/template support is also installed.
set(PRIV_HDRS
    application_priv.hpp
    event_loop_backend.hpp
    event_loop_backend_epoll_priv.hpp
    event_loop_backend_kqueue_priv.hpp
    event_thread_priv.hpp
    file_priv.hpp
    io_device_priv.hpp
    object_priv.hpp
    process_priv.hpp
    process_request_priv.hpp
    signal_priv.hpp
    thread_context.hpp
    timer_heap.hpp
    timer_priv.hpp
)

# Library source files
set(SRCS
    application.cpp
    command_argv.cpp
    command_line_parser.cpp
    event_loop.cpp
    event_thread.cpp
    file.cpp
    ini_file.cpp
    io_device.cpp
    json.cpp
    logging.cpp
    object.cpp
    process.cpp
    process_request_priv.cpp
    scoped_event_loop.cpp
    thread_context.cpp
    timer.cpp
    text_validation.cpp
    time_source.cpp
    utils.cpp
    uuid.cpp
)

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("#include <unistd.h>\nint main() { return _Fork() < 0; }" JB_HAVE_LINUX_FORK)
    if (NOT JB_HAVE_LINUX_FORK)
        message(FATAL_ERROR "Linux Process requires a compile/link-available _Fork(); fork() fallback is unsupported")
    endif()
    list(APPEND SRCS event_loop_backend_epoll.cpp process_posix_priv.cpp process_linux_priv.cpp)
    list(APPEND PRIV_HDRS process_posix_priv.hpp)
elseif (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    list(APPEND SRCS event_loop_backend_kqueue.cpp process_posix_priv.cpp process_macos_priv.cpp)
    list(APPEND PRIV_HDRS process_posix_priv.hpp)
elseif (CMAKE_SYSTEM_NAME MATCHES "FreeBSD|OpenBSD|NetBSD")
    list(APPEND SRCS event_loop_backend_kqueue.cpp)
else()
    message(FATAL_ERROR "Unsupported platform: ${CMAKE_SYSTEM_NAME}")
endif()

add_library(${TARGET} STATIC)

target_sources(${TARGET}
    PRIVATE
        ${SRCS}
        ${PRIV_HDRS}
        ${HDRS}
)

target_compile_features(${TARGET} PUBLIC cxx_std_20)

target_link_libraries(${TARGET}
    PUBLIC fmt::fmt
    PRIVATE $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>
)

jobu_install_library(${TARGET} core COMPONENT Core HEADERS ${HDRS}
    SUPPORT_HEADERS
        application_priv.hpp
        event_loop_backend.hpp
        object_priv.hpp
        signal_priv.hpp
        thread_context.hpp
        timer_heap.hpp)
