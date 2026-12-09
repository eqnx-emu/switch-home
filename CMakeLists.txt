cmake_minimum_required(VERSION 3.13)

# Switch Home: launcher (HOME) para Nintendo Switch com Atmosphere.
#
# Build (no msys2 do devkitPro, ver README.md):
#   cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
#   cmake --build build --target switch-home.nro   # homebrew para testar
#   cmake --build build --target exefs.nsp         # substituto do qlaunch

set(PLATFORM_SWITCH ON CACHE BOOL "Build para Nintendo Switch" FORCE)
set(BOREALIS_USE_DEKO3D ON CACHE BOOL "Renderizar com deko3d" FORCE)
set(BRLS_UNITY_BUILD OFF CACHE BOOL "Unity build do borealis" FORCE)

project(SwitchHome C CXX)

set(APP_NAME "Switch Home")
set(APP_AUTHOR "Switch Home")
set(APP_VERSION "0.1.0")
set(APP_TITLEID "0x0100000000001000")   # HOME oficial (qlaunch)

# Headers do portlibs (ex.: glm, usado pelo renderer deko3d do borealis).
include_directories(SYSTEM $ENV{DEVKITPRO}/portlibs/switch/include)

# borealis (UI). Mesmo fork e commit que o Equinox usa.
add_subdirectory(extern/borealis/library)

add_executable(switch-home src/main.cpp src/home_activity.cpp)
set_target_properties(switch-home PROPERTIES CXX_STANDARD 20)
target_include_directories(switch-home PRIVATE src)
target_link_libraries(switch-home borealis)

# ---------------------------------------------------------------------------
# romfs: recursos do borealis + os do projeto (romfs-src/). Gerado em build/.
# ---------------------------------------------------------------------------
set(ROMFS_DIR ${CMAKE_BINARY_DIR}/romfs)
set(ROMFS_SHADER_DIR ${ROMFS_DIR}/shaders)

add_custom_target(romfs
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ROMFS_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/extern/borealis/resources ${ROMFS_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/romfs-src ${ROMFS_DIR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ROMFS_SHADER_DIR}
    COMMENT "Montando romfs")

# Shaders do borealis (GLSL -> .dksh com uam), mesmas regras do Makefile do borealis.
file(GLOB BRLS_GLSL CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/extern/borealis/library/lib/extern/nanovg/deko3d/shaders/*.glsl)
set(DKSH_FILES)
foreach(glsl ${BRLS_GLSL})
    get_filename_component(name ${glsl} NAME_WE)
    if(name MATCHES "_vsh$")
        set(stage vert)
    elseif(name MATCHES "_fsh$")
        set(stage frag)
    else()
        message(FATAL_ERROR "Shader sem sufixo _vsh/_fsh: ${glsl}")
    endif()
    set(out ${ROMFS_SHADER_DIR}/${name}.dksh)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${ROMFS_SHADER_DIR}
        COMMAND ${NX_UAM_EXE} -s ${stage} -o ${out} ${glsl}
        DEPENDS ${glsl} romfs
        COMMENT "uam ${name}.glsl")
    list(APPEND DKSH_FILES ${out})
endforeach()
add_custom_target(shaders DEPENDS ${DKSH_FILES})

# ---------------------------------------------------------------------------
# .nro (homebrew, roda pelo hbmenu)
# ---------------------------------------------------------------------------
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/switch-home.nacp
    COMMAND ${NX_NACPTOOL_EXE} --create "${APP_NAME}" "${APP_AUTHOR}" "${APP_VERSION}"
            ${CMAKE_BINARY_DIR}/switch-home.nacp
    COMMENT "nacp")

add_custom_target(switch-home.nro
    DEPENDS switch-home shaders ${CMAKE_BINARY_DIR}/switch-home.nacp
    COMMAND ${NX_ELF2NRO_EXE} $<TARGET_FILE:switch-home> ${CMAKE_BINARY_DIR}/switch-home.nro
            --nacp=${CMAKE_BINARY_DIR}/switch-home.nacp
            --romfsdir=${ROMFS_DIR}
    COMMENT "Gerando switch-home.nro")

# ---------------------------------------------------------------------------
# exefs.nsp (substitui o HOME oficial). Vai em
#   /atmosphere/contents/0100000000001000/exefs.nsp
# O processo precisa se chamar qlaunch, com o npdm de config/npdm.json.
# ---------------------------------------------------------------------------
set(EXEFS_DIR ${CMAKE_BINARY_DIR}/exefs)
add_custom_target(exefs.nsp
    DEPENDS switch-home ${CMAKE_SOURCE_DIR}/config/npdm.json
    COMMAND ${CMAKE_COMMAND} -E make_directory ${EXEFS_DIR}
    COMMAND ${NX_NPDMTOOL_EXE} ${CMAKE_SOURCE_DIR}/config/npdm.json ${EXEFS_DIR}/main.npdm
    COMMAND ${NX_ELF2NSO_EXE} $<TARGET_FILE:switch-home> ${EXEFS_DIR}/main
    COMMAND ${NX_BUILD_PFS0_EXE} ${EXEFS_DIR} ${CMAKE_BINARY_DIR}/exefs.nsp
    COMMENT "Gerando exefs.nsp (qlaunch)")

add_dependencies(switch-home.nro romfs)
