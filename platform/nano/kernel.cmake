# The kernel and the Nano's platform, for the two IDF projects: the OS and the test firmware.
get_filename_component(NANO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../.. ABSOLUTE)

# The IDF components that platform/nano uses.
set(NANO_REQUIRES bootloader_support bt esp_app_format esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_sdmmc esp_event esp_hal_dma esp_hal_gpio esp_hal_lcd esp_hal_sd esp_hal_systimer esp_hal_uart esp_hal_usb esp_hal_wdt esp_hosted esp_hw_support esp_lcd esp_mm esp_netif esp_partition esp_psram esp_rom
                  esp_system esp_timer esp_wifi heap lwip nvs_flash riscv sdmmc)

# Adds to the component all but the two main.c. Call it after idf_component_register.
function(nano_add_kernel)
    file(GLOB sources CONFIGURE_DEPENDS ${NANO_ROOT}/kernel/*.c ${NANO_ROOT}/kernel/audio/*.c ${NANO_ROOT}/kernel/bluetooth/*.c ${NANO_ROOT}/kernel/copy/*.c
         ${NANO_ROOT}/kernel/fs/*.c ${NANO_ROOT}/kernel/input/*.c ${NANO_ROOT}/kernel/input/layouts/*.c
         ${NANO_ROOT}/kernel/net/*.c ${NANO_ROOT}/kernel/pc-link/*.c ${NANO_ROOT}/kernel/process/*.c ${NANO_ROOT}/kernel/resolver/*.c
         ${NANO_ROOT}/kernel/screen/*.c ${NANO_ROOT}/kernel/settings/*.c ${NANO_ROOT}/kernel/utilities/*.c ${NANO_ROOT}/kshell/*.c ${NANO_ROOT}/platform/nano/*.c ${NANO_ROOT}/platform/nano/*.S
         ${NANO_ROOT}/platform/shared/*.c)
    file(GLOB others CONFIGURE_DEPENDS ${NANO_ROOT}/third_party/fatfs/*.c ${NANO_ROOT}/third_party/monocypher/*.c)
    list(REMOVE_ITEM sources ${NANO_ROOT}/kernel/main.c ${NANO_ROOT}/platform/nano/main.c)
    target_sources(${COMPONENT_LIB} PRIVATE ${sources} ${others})
    # Others' code, which isn't written for our warnings.
    set_source_files_properties(${others} PROPERTIES COMPILE_OPTIONS -w)
    # These make each sample of each voice and stream: the time of the other files doesn't matter so much.
    set_source_files_properties(${NANO_ROOT}/kernel/audio/synth.c ${NANO_ROOT}/kernel/audio/samples.c
                                ${NANO_ROOT}/kernel/audio/mixer.c PROPERTIES COMPILE_OPTIONS -O2)
    # And these make each pixel of the monitor's picture, in an interrupt that has to be in time.
    set_source_files_properties(${NANO_ROOT}/platform/nano/video.c ${NANO_ROOT}/platform/nano/text-lines.c
                                PROPERTIES COMPILE_OPTIONS -O2)
    # build/nano has version.h, which the Makefile writes.
    target_include_directories(${COMPONENT_LIB} PRIVATE
        ${NANO_ROOT}/kernel ${NANO_ROOT}/kshell ${NANO_ROOT}/platform/nano ${NANO_ROOT}/platform/shared
        ${NANO_ROOT}/build/nano ${NANO_ROOT}/third_party/fatfs ${NANO_ROOT}/third_party/monocypher)
    # For heap_private.h: whether a crash left the heap locked is in no public header.
    idf_component_get_property(heap heap COMPONENT_DIR)
    target_include_directories(${COMPONENT_LIB} PRIVATE ${heap})
    # IDF's vfs has functions called console_write and console_read, and lwIP a mem_free. Ours get
    # another name for the linker only.
    target_compile_definitions(${COMPONENT_LIB} PRIVATE console_write=kernel_console_write
        console_read=kernel_console_read mem_free=kernel_mem_free)
    # Whether programs can touch only their own memory: PROTECTION=0 on make's command line sets it to 0.
    if(NOT DEFINED PROTECT_PROGRAMS)
        set(PROTECT_PROGRAMS 1)
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PROTECT_PROGRAMS=${PROTECT_PROGRAMS})
    if(PROTECT_PROGRAMS)
        # protection.c has the list of areas that takes the place of IDF's.
        target_link_libraries(${COMPONENT_LIB} INTERFACE
                              "-Wl,--wrap=esp_cpu_configure_region_protection")
    endif()
    # gnu17, not c17: IDF's headers use "asm".
    target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu17 -Wall -Wextra -Werror)
    # MODULE of module.h: linker.lf keeps its list, and this gives its ends the names of the PC's
    # linker.
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--defsym=__start_kernel_modules=_kernel_modules_start"
        "-Wl,--defsym=__stop_kernel_modules=_kernel_modules_end")
    # sd.c: the SDMMC controller is never deleted.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=sd_host_del_controller")
    # fault.c has the functions that take their place.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler"
                          "-Wl,--wrap=xt_unhandled_exception" "-Wl,--wrap=panicHandler")
endfunction()

# Packs `folder` into the image of /rom at each build, and flashes it with the program. With a
# second argument, a header, the image's checksum goes there (see make-rom.py).
# ROM_LIBRARIES: the names of the libraries of /rom/lib, which the Makefile has built in build/nano/lib/small.
# ROM_PROGRAMS: the same for the programs of /rom/bin, in build/nano/bin/small.
# Call it after nano_add_kernel.
function(nano_add_rom folder)
    set(image ${CMAKE_BINARY_DIR}/rom.img)
    if(ARGN)
        set(header --header ${ARGN})
    endif()
    if(NOT ROM_LIBRARIES)
        message(FATAL_ERROR "ROM_LIBRARIES isn't set: build with make nano")
    endif()
    foreach(library ${ROM_LIBRARIES})
        list(APPEND added --add lib/${library}=${NANO_ROOT}/build/nano/lib/small/${library})
    endforeach()
    foreach(program ${ROM_PROGRAMS})
        list(APPEND added --add bin/${program}=${NANO_ROOT}/build/nano/bin/small/${program})
    endforeach()
    partition_table_get_partition_info(size "--partition-name rom" "size")
    add_custom_target(rom_image ALL
        COMMAND ${NANO_ROOT}/scripts/make-rom.py --version-from ${NANO_ROOT}/build/nano/version.h
                --max-size ${size} ${header} ${added} ${folder} ${image}
        BYPRODUCTS ${image} ${ARGN}
        VERBATIM)
    esp_partition_register_target(rom ${image} FLASH_IN_PROJECT ALWAYS_PLAINTEXT DEPENDS rom_image)
endfunction()
