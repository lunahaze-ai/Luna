cmake_minimum_required(VERSION 3.24)
project(Luna VERSION 1.10.0 LANGUAGES CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Luna needs MSVC targeting x64.")
endif()

option(LUNA_DIAGNOSTICS "Write a diagnostics log next to Luna.exe (development only)" OFF)
option(LUNA_TESTS "Build the test and benchmark tools" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)  # static CRT: nothing to install

# This project sets its own optimization, exception and debug information flags.
foreach(config DEBUG RELEASE)
  set(CMAKE_CXX_FLAGS_${config} "")
  set(CMAKE_EXE_LINKER_FLAGS_${config} "")
endforeach()
set(CMAKE_CXX_FLAGS "/DWIN32 /D_WINDOWS")

# Shaders are compiled into headers.
find_program(FXC fxc REQUIRED
  HINTS "$ENV{WindowsSdkVerBinPath}/x64"
        "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
set(GENERATED ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GENERATED})
foreach(stage VS PS)
  string(TOLOWER ${stage} lower)
  add_custom_command(
    OUTPUT ${GENERATED}/Scale${stage}.h
    COMMAND ${FXC} /nologo /O3 /Qstrip_reflect /Qstrip_debug /T ${lower}_4_0 /E ${stage}Main
            /Vn kScale${stage} /Fh ${GENERATED}/Scale${stage}.h ${CMAKE_CURRENT_SOURCE_DIR}/src/capture/Scale.hlsl
    DEPENDS src/capture/Scale.hlsl
    VERBATIM)
endforeach()

add_library(luna_options INTERFACE)
target_include_directories(luna_options INTERFACE src ${GENERATED})
target_compile_definitions(luna_options INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(luna_options INTERFACE
  $<$<COMPILE_LANGUAGE:CXX>:/MP /permissive- /utf-8 /W4 /sdl /GR- /Gy /Gw /Zi /FS /guard:cf>)
target_link_libraries(luna_options INTERFACE
  mfplat mf mfuuid wmcodecdspuuid d3d11 dxgi dxguid ole32 user32 gdi32 shell32 shlwapi advapi32
  comctl32 gdiplus delayimp winhttp bcrypt version)

file(GLOB_RECURSE LUNA_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_executable(Luna WIN32 ${LUNA_SOURCES} ${GENERATED}/ScaleVS.h ${GENERATED}/ScalePS.h resources/Luna.rc)
target_link_libraries(Luna PRIVATE luna_options)
target_compile_definitions(Luna PRIVATE _HAS_EXCEPTIONS=0 $<$<BOOL:${LUNA_DIAGNOSTICS}>:LUNA_DIAGNOSTICS>)
target_compile_options(Luna PRIVATE $<$<COMPILE_LANGUAGE:CXX>:$<IF:$<CONFIG:Release>,/O1;/GL,/Od>>)
target_link_options(Luna PRIVATE
  /INCREMENTAL:NO /OPT:REF /OPT:ICF /guard:cf /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT
  /DEPENDENTLOADFLAG:0x800 /DEBUG:FULL "/PDBALTPATH:%_PDB%" /MANIFEST:NO $<$<CONFIG:Release>:/LTCG>)
# Loaded on first use, which keeps the idle process small.
foreach(dll mfplat mf d3d11 dxgi comctl32 gdiplus winhttp bcrypt version)
  target_link_options(Luna PRIVATE /DELAYLOAD:${dll}.dll)
endforeach()

if(CMAKE_BUILD_TYPE STREQUAL "Release")
  add_custom_command(TARGET Luna POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_SOURCE_DIR}/dist
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Luna> ${CMAKE_CURRENT_SOURCE_DIR}/dist/Luna-${PROJECT_VERSION}.exe)
endif()

if(LUNA_TESTS)
  enable_testing()
  foreach(tool LunaTest EncodeBench)
    add_executable(${tool} tests/${tool}.cpp tests/Scenes.h src/encoding/Encoders.cpp src/encoding/RecordingWriter.cpp
      src/platform/Common.cpp src/audio/AudioSource.cpp src/capture/Displays.cpp src/recording/RecordingFile.cpp)
    target_link_libraries(${tool} PRIVATE luna_options winmm mfreadwrite)
    target_compile_definitions(${tool} PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${tool} PRIVATE /O2 /EHsc /fp:fast /wd4100 /wd4244)
  endforeach()
  add_test(NAME unit COMMAND LunaTest unit)
endif()
