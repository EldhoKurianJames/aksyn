cmake_minimum_required(VERSION 3.20)
project(AKSYN_AudioStream CXX)

# ---------------------------------------------------------------
# Require C++17 (needed for std::clamp, std::filesystem, etc.)
# ---------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------
# MSVC-specific flags (recommended to avoid Device Guard issues)
# Build with Visual Studio / cl.exe for trusted binaries.
# ---------------------------------------------------------------
if(MSVC)
    add_compile_options(
        /W3          # Warning level 3
        /WX-         # Warnings are not errors
        /MP          # Multi-processor compilation
        /O2          # Speed optimisation (Release)
        /EHsc        # Standard C++ exception handling
    )
    add_compile_definitions(_WIN32_WINNT=0x0601)  # Windows 7+
else()
    add_compile_options(-Wall -Wextra -O2)
endif()

# ---------------------------------------------------------------
# Find PortAudio
# Install with: vcpkg install portaudio:x64-windows
# Then configure: cmake -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake ..
# ---------------------------------------------------------------
find_package(portaudio CONFIG REQUIRED)

# ---------------------------------------------------------------
# Shared / common sources
# ---------------------------------------------------------------
set(COMMON_SOURCES
    common/Packet.cpp
    common/Logger.cpp
    utils/time_utils.cpp
    utils/resampler.cpp
)

# ---------------------------------------------------------------
# Sender executable (Node A)
# ---------------------------------------------------------------
add_executable(sender
    ${COMMON_SOURCES}
    sender/audio_capture.cpp
    sender/udp_sender.cpp
    sender/sender.cpp
)

target_include_directories(sender PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(sender PRIVATE
    portaudio              # PortAudio (via vcpkg)
    Ws2_32                 # Winsock2
    winmm                  # Windows multimedia (PA may need it)
)

# ---------------------------------------------------------------
# Receiver executable (Node B)
# ---------------------------------------------------------------
add_executable(receiver
    ${COMMON_SOURCES}
    receiver/jitter_buffer.cpp
    receiver/audio_playback.cpp
    receiver/udp_receiver.cpp
    receiver/receiver.cpp
)

target_include_directories(receiver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(receiver PRIVATE
    portaudio
    Ws2_32
    winmm
)

# ---------------------------------------------------------------
# Copy frontend/ to the build directory next to the executables
# so receiver.exe can serve the files from its CWD.
# ---------------------------------------------------------------
add_custom_command(TARGET receiver POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/frontend"
        "$<TARGET_FILE_DIR:receiver>/frontend"
    COMMENT "Copying frontend/ to build directory"
)

# ---------------------------------------------------------------
# Output paths (optional – keeps binaries in one place)
# ---------------------------------------------------------------
set_target_properties(sender receiver PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Also copy frontend to bin/
add_custom_command(TARGET receiver POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/frontend"
        "${CMAKE_BINARY_DIR}/bin/frontend"
    COMMENT "Copying frontend/ to bin/"
)

message(STATUS "")
message(STATUS "=== AKSYN Build Configuration ===")
message(STATUS "  C++ standard : C++17")
message(STATUS "  Compiler     : ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "  Build type   : ${CMAKE_BUILD_TYPE}")
message(STATUS "=================================")
message(STATUS "")
message(STATUS "Run sender  : sender.exe  <receiver_ip> <port>")
message(STATUS "Run receiver: receiver.exe [port]")
message(STATUS "Dashboard   : http://localhost:8080")
message(STATUS "")
