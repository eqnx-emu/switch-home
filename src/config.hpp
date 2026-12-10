#pragma once
// Preferencias do Switch Home em sdmc:/switch/switch-home/config.ini (chave=valor).
// Cada set() grava o arquivo na hora (so se o valor mudou), a nao ser que haja um
// config::Batch vivo: ai grava uma vez quando o ultimo Batch sai de escopo.
// A gravacao e atomica: escreve config.ini.tmp e troca, com config.ini.bak de reserva.

#include <cstdint>
#include <string>
#include <vector>

namespace config
{

std::string get(const std::string& key, const std::string& fallback = "");
bool getBool(const std::string& key, bool fallback);
uint64_t getU64(const std::string& key, uint64_t fallback);

void set(const std::string& key, const std::string& value);
void setBool(const std::string& key, bool value);
void setU64(const std::string& key, uint64_t value);

// Agrupa varios set() numa gravacao so.
struct Batch
{
    Batch();
    ~Batch();
    Batch(const Batch&)            = delete;
    Batch& operator=(const Batch&) = delete;
};

// Listas separadas por '|'.
std::vector<std::string> getList(const std::string& key);
void setList(const std::string& key, const std::vector<std::string>& values);

// Ordem e pastas das fileiras (order_*, folders_*, folder_*) sao separadas entre
// emuMMC e sysMMC (o cartao e o mesmo). No emuMMC as chaves ganham o prefixo "emu.";
// no primeiro uso no emuMMC, o layout atual e copiado para la.
bool isEmummc();
std::string layoutKey(const std::string& key);

// Arquivos opcionais que o usuario coloca no cartao.
inline const char* MUSIC_PATH      = "sdmc:/switch/switch-home/music.wav";
inline const char* BACKGROUND_PATH = "sdmc:/switch/switch-home/background.jpg";
inline const char* ICONS_DIR       = "sdmc:/switch/switch-home/icons/";
bool exists(const char* path);

} // namespace config
