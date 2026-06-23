set(DSP_SRC_DIR  ${LN_SDK_ROOT}/mcu/CMSIS_DSP/Source)
set(DSP_INC_DIR  ${LN_SDK_ROOT}/mcu/CMSIS_DSP/Include)
set(DSP_PRIV_INC ${LN_SDK_ROOT}/mcu/CMSIS_DSP/PrivateInclude)
set(CMSIS_CORE   ${LN_SDK_ROOT}/mcu/CMSIS_5.3.0)

file(GLOB_RECURSE DSP_SOURCES
    ${DSP_SRC_DIR}/BasicMathFunctions/*.c
    ${DSP_SRC_DIR}/BayesFunctions/*.c
    ${DSP_SRC_DIR}/CommonTables/*.c
    ${DSP_SRC_DIR}/ComplexMathFunctions/*.c
    ${DSP_SRC_DIR}/ControllerFunctions/*.c
    ${DSP_SRC_DIR}/DistanceFunctions/*.c
    ${DSP_SRC_DIR}/FastMathFunctions/*.c
    ${DSP_SRC_DIR}/FilteringFunctions/*.c
    ${DSP_SRC_DIR}/InterpolationFunctions/*.c
    ${DSP_SRC_DIR}/MatrixFunctions/*.c
    ${DSP_SRC_DIR}/QuaternionMathFunctions/*.c
    ${DSP_SRC_DIR}/StatisticsFunctions/*.c
    ${DSP_SRC_DIR}/SupportFunctions/*.c
    ${DSP_SRC_DIR}/SVMFunctions/*.c
    ${DSP_SRC_DIR}/TransformFunctions/*.c
    ${DSP_SRC_DIR}/WindowFunctions/*.c
)

# Exclude template/helper files that start with '_' (NEON-specific, included
# by other .c files via #include -- must NOT be compiled independently).
list(FILTER DSP_SOURCES EXCLUDE REGEX "/_[^/]+\\.c$")

set_directory_properties(PROPERTIES INCLUDE_DIRECTORIES "")

set(DSP_LIB_STATIC  "${CHIP_SERIAL}_dsp")
add_library(${DSP_LIB_STATIC} STATIC ${DSP_SOURCES})

add_custom_command(TARGET ${DSP_LIB_STATIC}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "regenerate static library: ${DSP_LIB_STATIC}"
    COMMAND ${CMAKE_COMMAND} -E copy lib${DSP_LIB_STATIC}.a  ${LN_SDK_ROOT}/lib/gcclib/
    WORKING_DIRECTORY  ${LIBRARY_OUTPUT_PATH}
)

target_include_directories(${DSP_LIB_STATIC}
    PUBLIC
        ${DSP_INC_DIR}
        ${CMSIS_CORE}
    PRIVATE
        ${DSP_PRIV_INC}
)

target_compile_definitions(${DSP_LIB_STATIC}
    PUBLIC
        ARM_MATH_CM4
        ARM_MATH_LOOPUNROLL
    PRIVATE
        __FPU_PRESENT=1
)
