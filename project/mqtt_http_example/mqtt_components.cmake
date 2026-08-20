###############################################################################
# mqtt_http_example 组件集成（AWS coreMQTT + mbedtls TLS + httpsclient）
#
# 参考 keil_ln882h_rel/firmware_XIP.uvprojx 的源文件/头文件清单，把以下第三方
# 组件编成一个独立静态库 `mqtt_components`，便于单独用 -w 屏蔽其海量告警，
# 与工程主目标的严格告警标志（-Wall -Wextra -pedantic ...）隔离。
#
# 组件来源（均为厂商/第三方源码，不做修改）：
#   - 工程内 mqtt_client/        ：基于 AWS coreMQTT 的 MQTT 客户端封装
#   - components/aws/            ：AWS coreMQTT + backoffAlgorithm + transport + posix_compat
#   - components/net/mbedtls/    ：mbedtls（含 LN 平台 port_ln）
#   - components/net/httpsclient ：HTTPS 客户端（示例，默认未被 usr_app 调用，--gc-sections 会裁剪）
#   - components/utils/fastpbkdf2：ln_psk_calc 依赖
###############################################################################

set(MQTT_CLI_DIR    ${CMAKE_CURRENT_SOURCE_DIR}/mqtt_client)
set(AWS_SDK_DIR     ${LN_SDK_ROOT}/components/aws/aws-iot-device-sdk-embedded-C)
set(AWS_PORT_DIR    ${LN_SDK_ROOT}/components/aws/aws_port)
set(MBEDTLS_DIR     ${LN_SDK_ROOT}/components/net/mbedtls)
set(HTTPSCLI_DIR    ${LN_SDK_ROOT}/components/net/httpsclient)
set(FASTPBKDF2_DIR  ${LN_SDK_ROOT}/components/utils/fastpbkdf2)
set(CJSON_DIR       ${LN_SDK_ROOT}/components/utils/cJSON)
set(FOTA_DIR        ${LN_SDK_ROOT}/components/fota/ota_agent)
set(PARTMGR_DIR     ${LN_SDK_ROOT}/components/fs/partition_mgr)

#------------------------------  头文件路径  ----------------------------------
set(MQTT_COMP_INC
    ${MQTT_CLI_DIR}                                             # core_mqtt_config.h / mqtt_client.h / onenet.h / onenet_token.h
    ${CMAKE_CURRENT_SOURCE_DIR}/app/component                   # socket_ota.h(onenet.c 的 OTA 下发入口)
    ${CJSON_DIR}                                                # cJSON.h(OneJSON 解析)
    ${AWS_SDK_DIR}/libraries/standard/coreMQTT/source/include    # core_mqtt.h / core_mqtt_state.h
    ${AWS_SDK_DIR}/libraries/standard/coreMQTT/source/interface  # transport_interface.h
    ${AWS_SDK_DIR}/libraries/standard/backoffAlgorithm/source/include
    ${AWS_PORT_DIR}/logging-stack                               # logging_levels.h / logging_stack.h
    ${AWS_PORT_DIR}/posix_compat                                # clock.h
    ${AWS_PORT_DIR}/transport                                   # network_transport.h
    ${MBEDTLS_DIR}/include
    ${MBEDTLS_DIR}/port_ln/include                              # mbedtls_config.h / timing_alt.h / threading_alt.h
    ${HTTPSCLI_DIR}/inc
    ${FASTPBKDF2_DIR}
    ${FOTA_DIR}                                                 # ota_image.h / ota_port.h(OTA 镜像校验)
    ${PARTMGR_DIR}                                              # flash_partition_mgr.h(ota_image.h 依赖)
)

#------------------------------  源文件  --------------------------------------
# AWS coreMQTT + backoffAlgorithm
file(GLOB  AWS_COREMQTT_SRC
    ${AWS_SDK_DIR}/libraries/standard/coreMQTT/source/core_mqtt.c
    ${AWS_SDK_DIR}/libraries/standard/coreMQTT/source/core_mqtt_serializer.c
    ${AWS_SDK_DIR}/libraries/standard/coreMQTT/source/core_mqtt_state.c
)
set(AWS_BACKOFF_SRC
    ${AWS_SDK_DIR}/libraries/standard/backoffAlgorithm/source/backoff_algorithm.c
)

# AWS 平台适配（传输层 + FreeRTOS 时钟）
set(AWS_PORT_SRC
    ${AWS_PORT_DIR}/transport/network_transport.c
    ${AWS_PORT_DIR}/posix_compat/clock_freertos.c
)

# mbedtls 主体（禁用的模块在 .c 内由 MBEDTLS_xxx_C 宏置空，编译安全；
# 未引用部分由 -ffunction-sections + --gc-sections 裁剪）
file(GLOB  MBEDTLS_LIB_SRC   ${MBEDTLS_DIR}/library/*.c)
set(MBEDTLS_PORT_SRC
    ${MBEDTLS_DIR}/port_ln/library/net_sockets.c
    ${MBEDTLS_DIR}/port_ln/library/platform.c
    ${MBEDTLS_DIR}/port_ln/library/threading_alt.c
    ${MBEDTLS_DIR}/port_ln/library/timing.c
)

set(MQTT_COMP_SRC
    ${MQTT_CLI_DIR}/mqtt_client.c
    ${MQTT_CLI_DIR}/onenet.c
    ${MQTT_CLI_DIR}/onenet_token.c
    ${MQTT_CLI_DIR}/protocol_gen.c
    ${CJSON_DIR}/cJSON.c
    ${AWS_COREMQTT_SRC}
    ${AWS_BACKOFF_SRC}
    ${AWS_PORT_SRC}
    ${MBEDTLS_LIB_SRC}
    ${MBEDTLS_PORT_SRC}
    ${HTTPSCLI_DIR}/src/httpsclient.c
    ${HTTPSCLI_DIR}/src/ca_cert_def.c
    ${FASTPBKDF2_DIR}/fastpbkdf2.c
    ${FOTA_DIR}/ota_image.c            # OTA 镜像头/整包校验(socket_ota 依赖)
    ${FOTA_DIR}/ota_port.c             # OTA flash/nvds 端口回调(ota_image 依赖)
    ${PARTMGR_DIR}/flash_partition_mgr.c  # 分区表查询(image_header_read 依赖)
)

add_library(mqtt_components STATIC ${MQTT_COMP_SRC})

# 头文件路径随库传播（PRIVATE：仅本库编译需要；usr_app.c 只用 mqtt_client.h，
# 该路径在主目标单独添加）。
target_include_directories(mqtt_components PRIVATE ${MQTT_COMP_INC})

# mbedtls 的 net_sockets.c / network_transport.c 用 lwIP BSD socket（getaddrinfo/
# socket/select/...），需要 lwip 的头；同时 lwip 目标 PUBLIC 暴露 proj_config.h /
# kernel / mcu 等路径，本库的平台适配文件依赖它们。
target_link_libraries(mqtt_components PRIVATE lwip)

# 屏蔽第三方组件告警（工程主目标仍是严格告警）
target_compile_options(mqtt_components PRIVATE -w)

# mbedtls 配置：使用 port_ln 下的 mbedtls_config.h（与 Keil 工程一致）。
target_compile_definitions(mqtt_components PRIVATE
    "MBEDTLS_CONFIG_FILE=<mbedtls_config.h>"
)
