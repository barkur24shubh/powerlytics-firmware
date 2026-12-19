# Toolchain file for the STM32 (Cortex-M) firmware.
#
# The compiler is found in this order:
#   1. TOOLBIN (environment), the folder holding arm-none-eabi-gcc
#   2. arm-none-eabi-gcc on PATH (CI and releases: scripts/install_arm_toolchain.sh, Arm GNU 13.3.rel1)
#   3. the GNU tools bundled with STM32CubeIDE on macOS
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(_fw_toolbin "$ENV{TOOLBIN}")
if(NOT _fw_toolbin)
  find_program(_fw_gcc_on_path arm-none-eabi-gcc)
  if(_fw_gcc_on_path)
    get_filename_component(_fw_toolbin "${_fw_gcc_on_path}" DIRECTORY)
  else()
    file(GLOB _fw_cubeide_bins
      "/Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*/tools/bin")
    if(_fw_cubeide_bins)
      list(SORT _fw_cubeide_bins)
      list(GET _fw_cubeide_bins -1 _fw_toolbin)
    endif()
  endif()
endif()
if(NOT _fw_toolbin OR NOT EXISTS "${_fw_toolbin}/arm-none-eabi-gcc")
  message(FATAL_ERROR "arm-none-eabi-gcc not found: set TOOLBIN to the folder that holds it")
endif()

set(CMAKE_C_COMPILER   "${_fw_toolbin}/arm-none-eabi-gcc")
set(CMAKE_ASM_COMPILER "${_fw_toolbin}/arm-none-eabi-gcc")
set(CMAKE_OBJCOPY      "${_fw_toolbin}/arm-none-eabi-objcopy" CACHE FILEPATH "objcopy")
set(CMAKE_SIZE         "${_fw_toolbin}/arm-none-eabi-size" CACHE FILEPATH "size")

# Cross builds cannot run a test executable; compile a library instead.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Every flag is set per target (cmake/firmware.cmake). No hidden defaults.
set(CMAKE_C_FLAGS_INIT "")
set(CMAKE_ASM_FLAGS_INIT "")
set(CMAKE_EXE_LINKER_FLAGS_INIT "")
