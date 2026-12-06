# PicoTube - video for the MSX2 with a PicoVerse 2350
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# Core2350B (RP2350B, 48 GPIOs) - same board definition as the PicoVerse firmware
set(PICO_BOARD pimoroni_pga2350 CACHE STRING "Board type")
# No RP2350-A2 "absolute" UF2 block (it would write the last page of the flash)
set(PICO_RP2350_A2_SUPPORTED 0 CACHE BOOL "" FORCE)

include(pico_sdk_import.cmake)
include(pico_extras_import.cmake)      # pico_audio_i2s

project(picotube C CXX ASM)
pico_sdk_init()

# Libraries (as the PicoVerse firmware and PicoSing have them in lib/)
set(FATFS_SD_PATH ${CMAKE_CURRENT_LIST_DIR}/lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico CACHE PATH "carlk3 no-OS-FatFS-SD-SDIO-SPI-RPi-Pico")
set(PICOMP3LIB_PATH ${CMAKE_CURRENT_LIST_DIR}/lib/picomp3lib CACHE PATH "ikjordan picomp3lib")
add_subdirectory(${FATFS_SD_PATH}/src build_sd_lib)
add_subdirectory(${PICOMP3LIB_PATH}/src picomp3lib_build)

# the Helix AAC-LC decoder (lib/helixaac: a movie's AAC sound), its memory the MP3 decoder's pool
set(HELIXAAC_PATH ${CMAKE_CURRENT_LIST_DIR}/lib/helixaac)
add_library(helixaac STATIC
    ${HELIXAAC_PATH}/aacdec.c ${HELIXAAC_PATH}/aactabs.c ${HELIXAAC_PATH}/bitstream.c ${HELIXAAC_PATH}/buffers.c
    ${HELIXAAC_PATH}/dct4.c ${HELIXAAC_PATH}/decelmnt.c ${HELIXAAC_PATH}/dequant.c ${HELIXAAC_PATH}/fft.c
    ${HELIXAAC_PATH}/filefmt.c ${HELIXAAC_PATH}/huffman.c ${HELIXAAC_PATH}/hufftabs.c ${HELIXAAC_PATH}/imdct.c
    ${HELIXAAC_PATH}/noiseless.c ${HELIXAAC_PATH}/pns.c ${HELIXAAC_PATH}/stproc.c ${HELIXAAC_PATH}/tns.c
    ${HELIXAAC_PATH}/trigtabs.c)
target_include_directories(helixaac PUBLIC ${HELIXAAC_PATH})
target_compile_definitions(helixaac PRIVATE ARDUINO=1)
target_compile_options(helixaac PRIVATE -O2 -w)

# The card is on SPI: leave out the SD library's SDIO driver and crash recorder
# (sd_stubs.c stands in, as in PicoSing)
get_target_property(_sd_srcs no-OS-FatFS-SD-SDIO-SPI-RPi-Pico INTERFACE_SOURCES)
list(FILTER _sd_srcs EXCLUDE REGEX "SDIO/rp2040_sdio\\.c$|src/crash\\.c$")
set_target_properties(no-OS-FatFS-SD-SDIO-SPI-RPi-Pico PROPERTIES INTERFACE_SOURCES "${_sd_srcs}")
set_source_files_properties(sd_stubs.c PROPERTIES INCLUDE_DIRECTORIES ${FATFS_SD_PATH}/src/sd_driver/SDIO)

add_executable(picotube
    main.c
    proto.c
    render.c
    app.c
    pcview.c
    pclink.c
    vstream.c
    movie.c
    history.c
    plist.c
    covers.c
    title_ptv.c
    fetch.c
    yt.c
    wifitest.c
    netsrc.c
    media.c
    sound_pico.c
    net/esp.c
    net/web.c
    net/link.c
    usb_cdc.c
    hw_config.c
    sd_stubs.c
    pva/pva_decode.c
    pva/pva_viz.c
    pva/pva_eq.c
    audio/audio_hal.c
    audio/mp3_alloc_dispatch.c
)

pico_generate_pio_header(picotube ${CMAKE_CURRENT_LIST_DIR}/msx_bus.pio)

pico_set_program_name(picotube "picotube")
pico_set_program_version(picotube "1.14")
pico_enable_stdio_uart(picotube 0)
pico_enable_stdio_usb(picotube 0)

target_link_libraries(picotube
    pico_stdlib
    pico_multicore
    hardware_pio
    hardware_flash
    hardware_uart
    tinyusb_device
    pico_unique_id
    hardware_dma
    pico_audio_i2s
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
    picomp3lib
    helixaac
)

# The MP3 decoder's state comes from the arena (as in PicoAmp and PicoSing)
set_source_files_properties(${PICOMP3LIB_PATH}/src/buffers.c PROPERTIES
    COMPILE_DEFINITIONS "MPDEC_ALLOCATOR=pv_mp3_alloc"
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/audio/mp3_alloc_dispatch.h")
target_compile_definitions(picotube PRIVATE PICO_AUDIO_I2S_PIO=0)
# the heap: the sound's I2S buffers (pico-extras, 2 x 1 KB), stdout's buffer and FatFs's
# long-name buffers (1.1 KB) at run time; reserved, so a build whose RAM leaves less
# fails to link instead of panicking on the cartridge (1.10's first build: 3 KB left)
target_compile_definitions(picotube PRIVATE PICO_HEAP_SIZE=0x1800)

target_include_directories(picotube PRIVATE ${CMAKE_CURRENT_LIST_DIR})
# PicoTube's FatFs settings (more partitions, their labels: FF_MULTI_PARTITION, FF_USE_LABEL)
# before the library's own ffconf.h
target_include_directories(picotube BEFORE PRIVATE ${CMAKE_CURRENT_LIST_DIR}/fatfs)
target_compile_options(picotube PRIVATE -Wall -O2)

# PICOTUBE_DUAL: PicoTube for the one .uf2 with PicoAmp (tools/dual_uf2.py): linked at 8 MB
# into the flash (PicoAmp's firmware starts it there), its settings at 9 MB, and A in the
# player and the browser goes back to PicoAmp
# (a test build: the history is not written)
if (PT_NO_HIST_WRITE)
    target_compile_definitions(picotube PRIVATE PT_NO_HIST_WRITE=1)
endif()

option(PICOTUBE_DUAL "PicoTube next to PicoAmp in one firmware" OFF)
if (PICOTUBE_DUAL)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/dual_ld/pico_flash_region.ld
        "FLASH(rx) : ORIGIN = 0x10800000, LENGTH = 8 * 1024 * 1024\n")
    pico_add_linker_script_override_path(picotube ${CMAKE_CURRENT_BINARY_DIR}/dual_ld FILES pico_flash_region.ld)
    target_compile_definitions(picotube PRIVATE PICOTUBE_DUAL=1 PT_FLASH_BASE=0x800000u)
endif()

pico_add_extra_outputs(picotube)
