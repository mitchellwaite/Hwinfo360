# hwinfo360: shows the console's board, CPU, GPU, RAM, DVD drive and temperatures, and tests RAM (README.md). Built
# with xsdk as its samples/template is.
cmake_minimum_required(VERSION 3.25)
project(hwinfo360 C ASM)

# The exports xsdk's import table doesn't list get their records from xsdk's own generator and imports.txt.
set(imports HalGetMemoryInformation HalReadWritePCISpace HalSendSMCMessage XboxHardwareInfo)
set(imports_dir "${CMAKE_CURRENT_BINARY_DIR}/imports")
list(TRANSFORM imports PREPEND "${imports_dir}/" OUTPUT_VARIABLE import_sources)
list(TRANSFORM import_sources APPEND ".S")
add_custom_command(OUTPUT ${import_sources}
	COMMAND python3 "${XSDK_ROOT}/tools/gen_imports.py" "${CMAKE_CURRENT_SOURCE_DIR}/imports.txt" "${imports_dir}"
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/imports.txt" "${XSDK_ROOT}/tools/gen_imports.py"
	VERBATIM)

add_executable(hwinfo360 main.c ramtest.c temps.c ${import_sources})
set_target_properties(hwinfo360 PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(hwinfo360 PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Werror>)
xsdk_add_xex(hwinfo360 TITLE_ID 0x48573336 NAME "Hwinfo360" VERSION 1.0.0.0)
