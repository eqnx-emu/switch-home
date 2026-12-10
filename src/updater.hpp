#pragma once

// Atualizacao OTA pelo GitHub Releases (repositorio publico, sem token).
// Atualiza o HOME instalado de verdade:
//   exefs.nsp -> sdmc:/atmosphere/contents/0100000000001000/exefs.nsp (copia antiga em exefs.nsp.bak)
//   romfs.bin -> sdmc:/switch/switch-home/romfs.bin (fontes, shaders e imagens)
// As funcoes bloqueiam: chame fora da thread da interface (brls::async).

#include <atomic>
#include <functional>
#include <string>

#ifndef SWITCH_HOME_VERSION
#define SWITCH_HOME_VERSION "0.0.0"
#endif

namespace updater
{

constexpr const char* REPO = "eqnx-emu/switch-home";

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
    long long exefsSize = -1;   // "size" do asset (-1 = desconhecido)
    long long romfsSize = -1;
    std::string exefsSha256;    // "digest" do asset sem o "sha256:" (vazio = sem conferencia)
    std::string romfsSha256;
    std::string error;
};

// Monta o romfs da HOME instalada (romfs.bin, ou romfs.bin.bak se o principal
// faltar/estiver ruim). So faz sentido rodando como NSO.
bool mountInstalledRomfs();

// No boot: instala um romfs.bin.new deixado pelo PC/FTP (o romfs.bin em uso fica
// travado com a HOME rodando). Se o OTA caiu entre a troca do romfs e a do exefs
// (exefs.nsp.part sobrou e romfs.bin.part nao), devolve o romfs antigo.
void recoverInterruptedInstall();

// true enquanto o OTA esta com o romfs desmontado (renames em andamento).
// Quem le romfs:/ em outra thread (carregador de homebrew) deve esperar.
bool romfsSwapping();

// Versao em execucao (definida no CMake).
inline const char* currentVersion() { return SWITCH_HOME_VERSION; }

// true se "a" for mais nova que "b" (compara numeros separados por ponto).
bool isNewer(const std::string& a, const std::string& b);

// Consulta o ultimo Release publicado.
Release fetchLatest();

// Baixa os dois arquivos, confere e troca os instalados. progress recebe 0-100.
// Retorna "" em caso de sucesso, ou a mensagem de erro. Em qualquer erro os
// arquivos instalados voltam ao estado anterior e o romfs fica montado de novo.
std::string install(const Release& release, const std::function<void(int)>& progress);

// Erro devolvido por installAsset quando cancel virou true no meio do download.
constexpr const char* CANCELED = "Download cancelado";

// Baixa o asset de um .nro do ultimo Release de outro repositorio publico (ex.:
// eqnx-emu/Equinox, Equinox.nro) para path. Grava em path.part, confere tamanho,
// sha256 e o cabecalho NRO, e so entao troca. progress recebe 0-100; cancel pode
// ser nullptr. Retorna "" em caso de sucesso, ou a mensagem de erro.
std::string installNroAsset(const std::string& repo, const std::string& asset, const std::string& path,
    const std::function<void(int)>& progress, const std::atomic<bool>* cancel);

} // namespace updater
