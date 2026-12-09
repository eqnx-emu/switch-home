#pragma once

// Atualizacao OTA pelo GitHub Releases (repositorio publico, sem token).
// Atualiza o HOME instalado de verdade:
//   exefs.nsp -> sdmc:/atmosphere/contents/0100000000001000/exefs.nsp (copia antiga em exefs.nsp.bak)
//   romfs.bin -> sdmc:/switch/switch-home/romfs.bin (fontes, shaders e imagens)
// As funcoes bloqueiam: chame fora da thread da interface (brls::async).

#include <functional>
#include <string>

#ifndef SWITCH_HOME_VERSION
#define SWITCH_HOME_VERSION "0.0.0"
#endif

namespace updater
{

constexpr const char* REPO = "luizfbalves/switch-home";

constexpr const char* EXEFS_ASSET = "exefs.nsp";
constexpr const char* ROMFS_ASSET = "romfs.bin";

constexpr const char* EXEFS_PATH = "sdmc:/atmosphere/contents/0100000000001000/exefs.nsp";
constexpr const char* ROMFS_PATH = "sdmc:/switch/switch-home/romfs.bin";

struct Release
{
    bool ok = false;
    std::string version;   // sem o "v" (ex.: 0.4.0)
    std::string exefsUrl;
    std::string romfsUrl;
    std::string error;
};

// Versao em execucao (definida no CMake).
inline const char* currentVersion() { return SWITCH_HOME_VERSION; }

// true se "a" for mais nova que "b" (compara numeros separados por ponto).
bool isNewer(const std::string& a, const std::string& b);

// Consulta o ultimo Release publicado.
Release fetchLatest();

// Baixa os dois arquivos, confere e troca os instalados. progress recebe 0-100.
// Retorna "" em caso de sucesso, ou a mensagem de erro (nada e trocado se o download falhar).
std::string install(const Release& release, const std::function<void(int)>& progress);

} // namespace updater
