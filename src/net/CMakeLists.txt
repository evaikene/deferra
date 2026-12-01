set(TARGET net)

message("** Setting up ${TARGET}")

# Public headers exposed to library users
set(HDRS
    http_client.hpp
    local_server.hpp
    local_socket.hpp
    tcp_socket.hpp
)

# Private headers not exposed to library users
set(PRIV_HDRS
    http_capture_priv.hpp
    http_validation_priv.hpp
    listener_setup_priv.hpp
    local_server_priv.hpp
    local_socket_priv.hpp
    tcp_socket_priv.hpp
)

# Library source files
set(SRCS
    http_capture_priv.cpp
    http_client.cpp
    http_validation_priv.cpp
    tcp_socket.cpp
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND SRCS
        local_server_linux.cpp
        local_socket_linux.cpp
    )
elseif(CMAKE_SYSTEM_NAME MATCHES "Darwin")
    list(APPEND SRCS
        local_server_macos.cpp
        local_socket_macos.cpp
    )
    list(APPEND PRIV_HDRS
        local_ipc_macos_priv.hpp
    )
endif()

add_library(${TARGET} STATIC)

target_sources(${TARGET}
    PRIVATE
        ${SRCS}
        ${PRIV_HDRS}
        ${HDRS}
)

target_compile_features(${TARGET} PUBLIC cxx_std_20)

target_compile_definitions(${TARGET}
    PRIVATE
        $<$<PLATFORM_ID:Linux>:_GNU_SOURCE>
)

target_link_libraries(${TARGET} PUBLIC core)

jobu_install_library(${TARGET} net COMPONENT Net HEADERS ${HDRS})

add_subdirectory(http)
