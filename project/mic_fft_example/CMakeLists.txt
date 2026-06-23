include(ProjModuleCollect.cmake)

set(PROJ_ALL_SRC
    app/main.c
    app/usr_app.c
    app/usr_ble_app.c
    bsp/serial_hw.c
    bsp/drv_adc_measure.c
    bsp/drv_adc_mic.c
    bsp/drv_mic_fft.c    
    startup/startup_${CHIP_SERIAL}_gcc.c
    ${MODULE_SRC}
)

set(COMP_DHCPD_SUPPORT          ON  PARENT_SCOPE)
set(COMP_LWIP_SUPPORT           ON  PARENT_SCOPE)

#----------------------------   project output elf   ---------------------------
set(TARGET_ELF_NAME                         ${USER_PROJECT})
set(pro_executable_target                   ${TARGET_ELF_NAME}.elf)
add_executable(${pro_executable_target}     ${PROJ_ALL_SRC})

# COMP_DSP_SUPPORT=ON  : DSP target is built from source by mcu/CMakeLists.txt
# COMP_DSP_SUPPORT=OFF : link the pre-built lib/gcclib/libln882h_dsp.a directly
if(COMP_DSP_SUPPORT)
    set(DSP_LINK_TARGET ${CHIP_SERIAL}_dsp)
else()
    set(DSP_LINK_TARGET ln882h_dsp)  # resolved via target_link_directories -> lib/gcclib/
endif()

target_link_libraries(${pro_executable_target}
    PUBLIC
    ${CHIP_SERIAL}_ble_full_stack
    ln::dhcpd
    lwip
    ${CHIP_SERIAL}_wifi
    ${DSP_LINK_TARGET}
    -lc -lm -lnosys

    PRIVATE
    -T${LINKER_SCRIPT}
    ${EXTRA_LINK_FLAGS}
)

target_link_directories(${pro_executable_target}
    PRIVATE
    ${LN_SDK_ROOT}/lib/gcclib
)

target_include_directories(${pro_executable_target}
    PRIVATE
    app
    bsp
    cfg
    ${LN_SDK_ROOT}/mcu/CMSIS_DSP/Include
    ${LN_SDK_ROOT}/mcu/CMSIS_DSP/PrivateInclude
    ${LN_SDK_ROOT}/components/ble/ble_profiles/bas/basc/api
    ${LN_SDK_ROOT}/components/ble/ble_profiles/bas/bass/api

)

include(gcc/gcc-custom-build-stage.cmake)
