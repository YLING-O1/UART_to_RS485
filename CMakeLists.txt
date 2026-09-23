cmake_minimum_required(VERSION 3.24)

# Select the embedded compiler before project() also for CLion's default profile.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/arm-none-eabi-gcc.cmake"
        CACHE FILEPATH "GNU Arm toolchain")
endif()
project(UART_to_RS485 VERSION 1.0 LANGUAGES C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(GD32_LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/ldscripts/gd32e23x_flash.ld"
    CACHE FILEPATH "GD32E230G6U6TR: 32 KiB Flash, 6 KiB RAM")
file(GLOB APP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/HLY/Src/*.c")
file(GLOB GD32_DRIVER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Firmware/GD32E23x_standard_peripheral/Source/*.c")

add_executable(${PROJECT_NAME}
    ${APP_SOURCES}
    ${GD32_DRIVER_SOURCES}
    Firmware/CMSIS/GD/GD32E23x/Source/system_gd32e23x.c
    Firmware/CMSIS/GD/GD32E23x/Source/syscalls.c
    gcc_startup/startup_gd32e23x.S
        HLY/Inc/drv_uart.h
        HLY/Src/drv_uart.c
        HLY/Inc/drv_rs485.h
        HLY/Src/drv_rs485.c
        HLY/Inc/drv_gpio.h
        HLY/Src/drv_gpio.c
        HLY/Inc/app_modbus.h
        HLY/Src/app_modbus.c
        HLY/Inc/app_health.h
        HLY/Src/app_health.c
        HLY/Inc/drv_watchdog.h
        HLY/Src/drv_watchdog.c
        HLY/Inc/app_bridge.h
        HLY/Src/app_bridge.c
)
set_target_properties(${PROJECT_NAME} PROPERTIES SUFFIX ".elf")
target_include_directories(${PROJECT_NAME} PRIVATE
    inc HLY/Inc Firmware/CMSIS
    Firmware/CMSIS/GD/GD32E23x/Include
    Firmware/GD32E23x_standard_peripheral/Include
        HLY/Inc
)
target_compile_definitions(${PROJECT_NAME} PRIVATE
    GD32E230 GD_ECLIPSE_GCC USE_STDPERIPH_DRIVER
    $<$<CONFIG:Debug>:DEBUG>)
target_compile_options(${PROJECT_NAME} PRIVATE
    -mcpu=cortex-m23 -mthumb -mfloat-abi=soft
    -ffunction-sections -fdata-sections
    "$<$<COMPILE_LANGUAGE:C>:-fsigned-char;-Wall;-Wextra>"
    "$<$<AND:$<COMPILE_LANGUAGE:C>,$<CONFIG:Debug>>:-Og;-g3>"
    "$<$<AND:$<COMPILE_LANGUAGE:C>,$<CONFIG:Release>>:-Os>"
    $<$<COMPILE_LANGUAGE:ASM>:-g3>)
target_link_options(${PROJECT_NAME} PRIVATE
    -mcpu=cortex-m23 -mthumb -mfloat-abi=soft
    --specs=nano.specs --specs=nosys.specs
    "-T${GD32_LINKER_SCRIPT}"
    -Wl,--gc-sections
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.map"
    -Wl,--print-memory-usage)
set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS "${GD32_LINKER_SCRIPT}")

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${PROJECT_NAME}>" "${PROJECT_NAME}.hex"
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${PROJECT_NAME}>" "${PROJECT_NAME}.bin"
    COMMAND "${CMAKE_SIZE}" "$<TARGET_FILE:${PROJECT_NAME}>"
    BYPRODUCTS "${PROJECT_NAME}.hex" "${PROJECT_NAME}.bin"
    COMMENT "Generating HEX/BIN and reporting firmware size" VERBATIM)

find_program(OPENOCD_EXECUTABLE NAMES openocd
    HINTS "E:/OpenOCD-20231002-0.12.0/bin")
set(OPENOCD_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/openocd/gd32e230-cmsis-dap.cfg"
    CACHE FILEPATH "OpenOCD board configuration; choose the matching probe")
if(OPENOCD_EXECUTABLE)
    add_custom_target(flash
        COMMAND "${OPENOCD_EXECUTABLE}" -f "${OPENOCD_CONFIG}"
            -c "program {$<TARGET_FILE:${PROJECT_NAME}>} verify reset exit"
        DEPENDS ${PROJECT_NAME} USES_TERMINAL VERBATIM)
    add_custom_target(gdb-server
        COMMAND "${OPENOCD_EXECUTABLE}" -f "${OPENOCD_CONFIG}"
        USES_TERMINAL VERBATIM)
endif()
