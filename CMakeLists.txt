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
set(APP_VERSION "0.5.0" CACHE STRING "Versao (o CI passa a da tag)")
set(APP_TITLEID "0x0100000000001000")   # HOME oficial (qlaunch)

# Headers do portlibs (ex.: glm, usado pelo renderer deko3d do borealis).
include_directories(SYSTEM $ENV{DEVKITPRO}/portlibs/switch/include)

# borealis (UI). Mesmo fork e commit que o Equinox usa, mais os ajustes do
# Switch Home em patches/ (aplicados uma vez; o submodulo nao e alterado no git).
set(BRLS_PATCH ${CMAKE_SOURCE_DIR}/patches/borealis-switch-home.patch)
execute_process(COMMAND git apply --check --reverse --ignore-whitespace ${BRLS_PATCH}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/extern/borealis
    RESULT_VARIABLE BRLS_PATCHED OUTPUT_QUIET ERROR_QUIET)
if(NOT BRLS_PATCHED EQUAL 0)
    execute_process(COMMAND git apply --ignore-whitespace --whitespace=nowarn ${BRLS_PATCH}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/extern/borealis
        RESULT_VARIABLE BRLS_APPLY)
    if(NOT BRLS_APPLY EQUAL 0)
        message(FATAL_ERROR "Nao foi possivel aplicar ${BRLS_PATCH}")
    endif()
    message(STATUS "Patch do borealis aplicado")
endif()
# borealis (UI). Mesmo fork e commit que o Equinox usa.
add_subdirectory(extern/borealis/library)

# Texto com FreeType (hinting leve) em vez do stb_truetype: letras mais lisas no
# portatil (1280x720 a 1:1). Requer o pacote switch-freetype do devkitPro.
target_compile_definitions(borealis PRIVATE FONS_USE_FREETYPE)
target_include_directories(borealis PRIVATE $ENV{DEVKITPRO}/portlibs/switch/include/freetype2)
# (o freetype do devkitPro usa harfbuzz no autohinter; ordem importa no link estatico)
target_link_libraries(borealis freetype harfbuzz freetype bz2 png z)

add_executable(switch-home src/main.cpp src/home_activity.cpp src/system_applet.cpp src/ecs_server.cpp src/updater.cpp src/config.cpp src/lock_activity.cpp src/settings_activity.cpp src/background_activity.cpp src/performance_activity.cpp src/quick_panel.cpp src/sysclk.cpp src/music.cpp src/theme.cpp src/usb_view.cpp src/greeny.cpp src/whats_new.cpp src/safe_mode.cpp src/pin.cpp src/shortcuts.cpp src/i18n.cpp src/stats_activity.cpp src/store.cpp src/store_activity.cpp src/profile.cpp src/remote.cpp extern/qrcodegen/qrcodegen.c)
target_compile_definitions(switch-home PRIVATE SWITCH_HOME_VERSION="${APP_VERSION}")
set_target_properties(switch-home PROPERTIES CXX_STANDARD 20)
target_include_directories(switch-home PRIVATE src extern/qrcodegen)
# minizip abre os zips da loja; mbedcrypto faz o md5 (o curl ja usa a mesma mbedtls).
target_link_libraries(switch-home borealis curl minizip mbedcrypto z)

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
            --icon=${CMAKE_SOURCE_DIR}/config/icon.jpg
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

# ---------------------------------------------------------------------------
# romfs.bin: os mesmos recursos do .nro, para o HOME instalado (exefs.nsp).
# Vai em sdmc:/switch/switch-home/romfs.bin (o OTA atualiza os dois juntos).
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# Carregador de homebrew (loader/, fork do nx-hbloader). Vai dentro do romfs, em
# romfs:/loader/{main,main.npdm}; o HOME o entrega ao Atmosphere na hora de abrir
# um .nro (codigo externo do ldr), sem arquivo nenhum em /atmosphere.
# ---------------------------------------------------------------------------
enable_language(ASM)
add_executable(shloader loader/main.c loader/trampoline.s)
target_include_directories(shloader PRIVATE loader)
target_compile_definitions(shloader PRIVATE VERSION="v${APP_VERSION}")
target_compile_options(shloader PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -Wall>)
target_link_options(shloader PRIVATE -Wl,-wrap,exit)

# Dois npdm com o mesmo NSO: applet/ (no lugar do Album, pouca memoria) e
# application/ (no lugar de um jogo instalado, memoria cheia, igual uLaunch).
set(LOADER_OUT ${ROMFS_DIR}/loader)
set(LOADER_FILES
    ${LOADER_OUT}/applet/main ${LOADER_OUT}/applet/main.npdm
    ${LOADER_OUT}/application/main ${LOADER_OUT}/application/main.npdm)
add_custom_command(OUTPUT ${LOADER_FILES}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${LOADER_OUT}/main ${LOADER_OUT}/main.npdm
    COMMAND ${CMAKE_COMMAND} -E make_directory ${LOADER_OUT}/applet ${LOADER_OUT}/application
    COMMAND ${NX_ELF2NSO_EXE} $<TARGET_FILE:shloader> ${LOADER_OUT}/applet/main
    COMMAND ${CMAKE_COMMAND} -E copy ${LOADER_OUT}/applet/main ${LOADER_OUT}/application/main
    COMMAND ${NX_NPDMTOOL_EXE} ${CMAKE_SOURCE_DIR}/loader/loader.json ${LOADER_OUT}/applet/main.npdm
    COMMAND ${NX_NPDMTOOL_EXE} ${CMAKE_SOURCE_DIR}/loader/loader_app.json ${LOADER_OUT}/application/main.npdm
    DEPENDS shloader ${CMAKE_SOURCE_DIR}/loader/loader.json ${CMAKE_SOURCE_DIR}/loader/loader_app.json romfs
    COMMENT "Carregador de homebrew (romfs:/loader)")
add_custom_target(loader_files DEPENDS ${LOADER_FILES})
add_dependencies(switch-home.nro loader_files)

find_program(NX_BUILD_ROMFS_EXE NAMES build_romfs HINTS "$ENV{DEVKITPRO}/tools/bin")
add_custom_target(romfs.bin
    DEPENDS shaders loader_files
    COMMAND ${NX_BUILD_ROMFS_EXE} ${ROMFS_DIR} ${CMAKE_BINARY_DIR}/romfs.bin
    COMMENT "Gerando romfs.bin")

# Pacote do Release: exefs.nsp + romfs.bin.
add_custom_target(release DEPENDS exefs.nsp romfs.bin)
