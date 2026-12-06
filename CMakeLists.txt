cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME ECG-IoT)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add user sources (自己的代码在 User/Src；例程库各住独立目录，逐目录枚举)
file(GLOB_RECURSE USER_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/User/Src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/User/LCD/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/User/IIC/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/User/CH455/*.c
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${USER_SOURCES}
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/User/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/User/LCD
    ${CMAKE_CURRENT_SOURCE_DIR}/User/IIC
    ${CMAKE_CURRENT_SOURCE_DIR}/User/CH455
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Optional provisioning image. Supply a local, untracked header that defines
# APP_WIFI_SSID and APP_WIFI_PASSPHRASE, then rebuild without it after provisioning.
set(ECG_WIFI_PROVISION_HEADER "" CACHE FILEPATH "Local HC-25 provisioning header")
if(ECG_WIFI_PROVISION_HEADER)
    get_filename_component(wifi_provision_header "${ECG_WIFI_PROVISION_HEADER}" ABSOLUTE)
    if(NOT EXISTS "${wifi_provision_header}")
        message(FATAL_ERROR "ECG_WIFI_PROVISION_HEADER does not point to a file")
    endif()
    set_property(SOURCE User/Src/app_wifi.c APPEND PROPERTY COMPILE_DEFINITIONS
        "APP_WIFI_PROVISION_HEADER=\"${wifi_provision_header}\"")
endif()

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)

# 每次链接后自动重新生成 .bin（烧录用），防止 bin 停留在旧版本被误烧
get_filename_component(ARM_TOOL_DIR ${CMAKE_C_COMPILER} DIRECTORY)
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${ARM_TOOL_DIR}/arm-none-eabi-objcopy -O binary
            $<TARGET_FILE:${CMAKE_PROJECT_NAME}>
            $<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>/${CMAKE_PROJECT_NAME}.bin
    COMMENT "Generating ${CMAKE_PROJECT_NAME}.bin"
)