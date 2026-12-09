// Entrada que o HOME (src/system_applet.cpp) manda ao carregador de homebrew.
#pragma once
#include <switch/types.h>

#define SH_LOADER_MAGIC 0x4C444853u  // "SHDL"
#define SH_LOADER_PROGRAM_ID 0x010000000000100DULL  // Album (PhotoViewer)

typedef struct {
    u32  magic;
    u32  flags;          // reservado
    char nro_path[512];  // ex.: sdmc:/switch/app.nro
    char nro_argv[2048]; // vazio = "\"<nro_path>\""
} ShLoaderInput;
