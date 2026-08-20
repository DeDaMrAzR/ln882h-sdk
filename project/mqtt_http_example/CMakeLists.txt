include(ProjModuleCollect.cmake)
include(mqtt_components.cmake)


set(PROJ_ALL_SRC
    app/main.c
    app/usr_app.c
    app/usr_ble_app.c
    app/usr_onenet_tm_user.c
    app/driver/socket_hal.c
    app/driver/hal_meter_stub.c
    app/driver/hal_meter_bl0942.c
    app/driver/hal_meter_bl0937.c
    app/component/socket_store.c
    app/component/socket_param.c
    app/component/socket_energy.c
    app/component/socket_clock.c
    app/component/socket_channel.c
    app/component/socket_meter.c
    app/component/socket_timer.c
    app/component/socket_proto.c
    app/component/socket_net_cfg.c
    app/component/socket_factory.c
    app/component/socket_ota.c
    bsp/serial_hw.c
    bsp/drv_adc_measure.c
    startup/startup_${CHIP_SERIAL}_gcc.c
    ${MODULE_SRC}
)

set(COMP_DHCPD_SUPPORT          ON  PARENT_SCOPE)
set(COMP_LWIP_SUPPORT           ON  PARENT_SCOPE)

#----------------------------   project output elf   ---------------------------
set(TARGET_ELF_NAME                         ${USER_PROJECT})
set(pro_executable_target                   ${TARGET_ELF_NAME}.elf)
add_executable(${pro_executable_target}     ${PROJ_ALL_SRC})

target_link_libraries(${pro_executable_target}
    PUBLIC
    ${CHIP_SERIAL}_ble_full_stack
    ln::dhcpd
    lwip
    ${CHIP_SERIAL}_wifi
    mqtt_components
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
    app/driver
    app/component
    bsp
    cfg
    mqtt_client
    # socket_ota.c：httpsclient 下载 + ota_agent 镜像校验(实现在 mqtt_components 库)
    ${LN_SDK_ROOT}/components/net/httpsclient/inc
    ${LN_SDK_ROOT}/components/net/mbedtls/include
    ${LN_SDK_ROOT}/components/fota/ota_agent
    ${LN_SDK_ROOT}/components/fs/partition_mgr
)

include(gcc/gcc-custom-build-stage.cmake)
