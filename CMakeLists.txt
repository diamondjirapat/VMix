cmake_minimum_required(VERSION 3.22)
project(VMix VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# --- JUCE ------------------------------------------------------------------
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE" CACHE PATH "Path to JUCE")
if(NOT EXISTS "${JUCE_DIR}/CMakeLists.txt")
  include(FetchContent)
  FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.12
    GIT_SHALLOW ON)
  FetchContent_MakeAvailable(JUCE)
else()
  add_subdirectory("${JUCE_DIR}" juce EXCLUDE_FROM_ALL)
endif()

# --- RNNoise 0.2 (noise suppression, BSD-3-Clause), built as a static library ---
set(RNNOISE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/rnnoise" CACHE PATH "Path to the RNNoise 0.2 sources")
if(NOT EXISTS "${RNNOISE_DIR}/src/denoise.c")
  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)  # extracted files get the extraction time
  endif()
  include(FetchContent)
  FetchContent_Declare(rnnoise
    URL https://github.com/xiph/rnnoise/releases/download/v0.2/rnnoise-0.2.tar.gz
    URL_HASH SHA256=90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37)
  FetchContent_MakeAvailable(rnnoise)   # autotools project: only downloads
  set(RNNOISE_DIR "${rnnoise_SOURCE_DIR}")
endif()
set(RNNOISE_SRC "${RNNOISE_DIR}/src")
add_library(vm_rnnoise STATIC
  ${RNNOISE_SRC}/denoise.c ${RNNOISE_SRC}/rnn.c ${RNNOISE_SRC}/pitch.c ${RNNOISE_SRC}/kiss_fft.c
  ${RNNOISE_SRC}/celt_lpc.c ${RNNOISE_SRC}/nnet.c ${RNNOISE_SRC}/nnet_default.c
  ${RNNOISE_SRC}/parse_lpcnet_weights.c ${RNNOISE_SRC}/rnnoise_data.c ${RNNOISE_SRC}/rnnoise_tables.c)
target_include_directories(vm_rnnoise PUBLIC "${RNNOISE_DIR}/include" PRIVATE "${RNNOISE_SRC}")
target_compile_definitions(vm_rnnoise PRIVATE DISABLE_DEBUG_FLOAT=1)
set_target_properties(vm_rnnoise PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64|i.86")
  # SSE4.1 / AVX2 kernels, picked at run time from the CPU's features
  target_sources(vm_rnnoise PRIVATE ${RNNOISE_SRC}/x86/x86_dnn_map.c ${RNNOISE_SRC}/x86/x86cpu.c
    ${RNNOISE_SRC}/x86/nnet_sse4_1.c ${RNNOISE_SRC}/x86/nnet_avx2.c)
  target_compile_definitions(vm_rnnoise PRIVATE RNN_ENABLE_X86_RTCD=1 CPU_INFO_BY_ASM=1)
  set_source_files_properties(${RNNOISE_SRC}/x86/nnet_sse4_1.c PROPERTIES COMPILE_OPTIONS "-msse4.1")
  set_source_files_properties(${RNNOISE_SRC}/x86/nnet_avx2.c PROPERTIES COMPILE_OPTIONS "-mavx;-mfma;-mavx2")
endif()
target_link_libraries(vm_rnnoise PRIVATE m)

# --- JACK (provided by pipewire-jack on modern distros) --------------------
find_package(PkgConfig REQUIRED)
pkg_check_modules(JACK REQUIRED IMPORTED_TARGET jack)

juce_add_gui_app(VMix
  PRODUCT_NAME "VMix"
  COMPANY_NAME "Llume")

target_sources(VMix PRIVATE
  src/Main.cpp
  src/engine/Pulse.cpp
  src/engine/FxChain.cpp
  src/engine/Engine.cpp
  src/engine/AppRouter.cpp
  src/engine/PluginHost.cpp
  src/engine/Session.cpp
  src/fx/BuiltinProcessors.cpp
  src/fx/BuiltinEditors.cpp
  src/ui/Theme.cpp
  src/ui/FxList.cpp
  src/ui/GridCells.cpp
  src/ui/MainComponent.cpp
  src/Core.cpp
  src/platform/SingleInstance.cpp
  src/platform/Tray.c)

# Tray icon (StatusNotifierItem over D-Bus) when libsystemd is available
pkg_check_modules(SYSTEMD IMPORTED_TARGET libsystemd)
if(SYSTEMD_FOUND)
  target_compile_definitions(VMix PRIVATE VM_HAVE_SNI=1)
  target_link_libraries(VMix PRIVATE PkgConfig::SYSTEMD)
else()
  message(STATUS "libsystemd not found: building without a tray icon")
endif()

target_include_directories(VMix PRIVATE src)
target_compile_options(VMix PRIVATE -Wno-float-equal)

target_compile_definitions(VMix PRIVATE
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:VMix,JUCE_PRODUCT_NAME>"
  JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:VMix,JUCE_VERSION>"
  JUCE_PLUGINHOST_VST3=1
  JUCE_PLUGINHOST_LADSPA=0
  JUCE_PLUGINHOST_LV2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_USE_XRANDR=1)

target_link_libraries(VMix PRIVATE
  juce::juce_dsp
  juce::juce_audio_basics
  juce::juce_audio_processors
  juce::juce_gui_extra
  PkgConfig::JACK
  vm_rnnoise
  PUBLIC
  juce::juce_recommended_config_flags)

# --- Offline DSP tests -----------------------------------------------------
juce_add_console_app(VMixTests PRODUCT_NAME "VMixTests")
target_sources(VMixTests PRIVATE tests/DspTests.cpp src/fx/BuiltinProcessors.cpp src/fx/BuiltinEditors.cpp src/ui/Theme.cpp)
target_include_directories(VMixTests PRIVATE src)
target_compile_definitions(VMixTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(VMixTests PRIVATE juce::juce_dsp juce::juce_audio_basics juce::juce_audio_formats juce::juce_audio_processors juce::juce_gui_extra vm_rnnoise
  PUBLIC juce::juce_recommended_config_flags)

# --- VST3 hosting test (builds a throw-away test plugin) --------------------
option(VM_BUILD_HOST_TEST "Build the VST3 hosting test" ON)
if(VM_BUILD_HOST_TEST)
  juce_add_plugin(TestGain
    PLUGIN_MANUFACTURER_CODE Vmtx
    PLUGIN_CODE Tgn1
    FORMATS VST3
    PRODUCT_NAME "TestGain"
    COPY_PLUGIN_AFTER_BUILD FALSE)
  target_sources(TestGain PRIVATE tests/TestGainPlugin.cpp)
  target_compile_definitions(TestGain PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
  target_link_libraries(TestGain PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

  juce_add_console_app(HostTest PRODUCT_NAME "HostTest")
  target_sources(HostTest PRIVATE tests/HostTest.cpp src/engine/FxChain.cpp)
  target_include_directories(HostTest PRIVATE src)
  target_compile_definitions(HostTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
  target_link_libraries(HostTest PRIVATE juce::juce_audio_basics juce::juce_audio_processors juce::juce_gui_extra
    PUBLIC juce::juce_recommended_config_flags)
endif()

# --- Effect editor window test ---------------------------------------------
juce_add_console_app(EditorTest PRODUCT_NAME "EditorTest")
target_sources(EditorTest PRIVATE tests/EditorTest.cpp src/engine/PluginHost.cpp src/engine/FxChain.cpp
  src/fx/BuiltinProcessors.cpp src/fx/BuiltinEditors.cpp src/ui/Theme.cpp src/ui/FxList.cpp)
target_include_directories(EditorTest PRIVATE src)
target_compile_definitions(EditorTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(EditorTest PRIVATE juce::juce_dsp juce::juce_audio_basics juce::juce_audio_processors juce::juce_gui_extra vm_rnnoise
  PUBLIC juce::juce_recommended_config_flags)
