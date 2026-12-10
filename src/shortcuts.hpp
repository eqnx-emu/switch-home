#pragma once
// Atalhos da fileira de homebrews: um site (abre no navegador do Switch) ou um .nro
// aberto com argumentos. Ficam em sdmc:/switch/switch-home/shortcuts.ini, que tambem
// da para editar no PC:
//
//   [atalho1]
//   type=site
//   name=Meu site
//   url=https://exemplo.com
//
//   [atalho2]
//   type=homebrew
//   name=RetroArch: SNES
//   nro=sdmc:/switch/retroarch_switch.nro
//   args=--menu
//
// Cada atalho vira uma entrada com o caminho falso PREFIX + id, para que
// ordem, pastas, favoritos e capa personalizada (icons/<id>.jpg) funcionem igual.

#include <string>
#include <vector>

namespace shortcuts
{

enum class Kind
{
    Homebrew,
    Site,
};

struct Shortcut
{
    std::string id;
    Kind kind = Kind::Site;
    std::string name;
    std::string target; // .nro (homebrew) ou endereco (site)
    std::string args;   // so homebrew
};

inline const char* FILE_PATH = "sdmc:/switch/switch-home/shortcuts.ini";
// Fora do cartao de proposito: nunca colide com um .nro de verdade.
inline const char* PREFIX    = "shortcut:";

std::vector<Shortcut> load();
// Cria o atalho (preenche s.id) e grava o arquivo. false se nao conseguiu gravar.
bool add(Shortcut& s);
// Apaga o atalho pelo id e grava o arquivo.
bool remove(const std::string& id);

// Caminho falso da entrada na fileira e o caminho de volta para o id ("" se nao e atalho).
std::string pathFor(const std::string& id);
std::string idFromPath(const std::string& path);

// Completa "exemplo.com" para "https://exemplo.com"; "" se nao parece um endereco.
std::string normalizeUrl(const std::string& url);

} // namespace shortcuts
