# =============================================================================
# Afterlife (LucasArts 1996, Windows 95 build) - static recompilation host (32-bit, MSVC x86)
#
#   py -3 tools/catalog.py && py -3 run_lift.py
#   build.cmd                # vcvarsall amd64_x86 + CMake + Ninja -> build/afterlife.exe
#   build\afterlife.exe --run
# =============================================================================
cmake_minimum_required(VERSION 3.20)
# The C runtime linked in: a test VM has no 32-bit VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(afterlife C)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "the host must be 32-bit: use build.cmd (vcvarsall amd64_x86)")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "runtime/native32 is MSVC x86 inline assembly")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(PCRECOMP "${CMAKE_SOURCE_DIR}/../pcrecomp" CACHE PATH "pcrecomp checkout")
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)
include(${PCRECOMP}/cmake/pcrecomp_present.cmake)

add_executable(afterlife
  src/runtime/host.c
  ${PCRECOMP}/runtime/native32/native32.c
  ${PCRECOMP}/runtime/native32/modules32.c
  ${PCRECOMP}/runtime/recomp32/image_loader.c
  ${PCRECOMP}/runtime/recomp32/recomp_trace.c
)
# The generated C at /Od (-DPCRECOMP_GEN_OPT=ON for /O2).
pcrecomp_gen_sources(afterlife)
# The window: the shared presenter (Direct3D 11, the F10 menu, the ini).
pcrecomp_present(afterlife)
target_include_directories(afterlife PRIVATE
  src/runtime src/recomp/gen ${PCRECOMP}/runtime/native32 ${PCRECOMP}/runtime/recomp32)
target_compile_definitions(afterlife PRIVATE RECOMP_RETADDR=0u _CRT_SECURE_NO_WARNINGS
                                                RECOMP_FLAT_MEMORY RECOMP_LOCAL_REGS)
# Linked high and not relocatable, so the guest's 0x00400000.. range is
# free. /NXCOMPAT is load-bearing: a native call into guest code faults, and
# that fault is the callback trampoline.
target_link_options(afterlife PRIVATE /BASE:0x60000000 /FIXED:NO /DYNAMICBASE:NO
                                         /NXCOMPAT /LARGEADDRESSAWARE /STACK:0x40000
                                         /MANIFESTUAC:NO /MAP)
set_source_files_properties(src/runtime/host.c PROPERTIES COMPILE_OPTIONS "/W3")
target_link_libraries(afterlife PRIVATE user32 gdi32 kernel32 winmm advapi32)

option(AL_TRACE "record a ring buffer of lifted function entries" OFF)
if(AL_TRACE)
  target_compile_definitions(afterlife PRIVATE RECOMP_TRACE=1)
endif()
