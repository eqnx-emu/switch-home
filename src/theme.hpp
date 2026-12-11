#pragma once
// Pacotes de tema: sdmc:/switch/switch-home/themes/<nome>/
//   theme.ini        base=light|dark, cream/ink/muted/band/surface=#rrggbb, name=...
//   background.jpg   fundo 1920x1080 (1280x720 tambem funciona)
//   music.wav        musica de fundo (PCM 16 bits, 48 kHz)
//   sounds/<som>.wav sons da interface (focus, click, back, ...)
//   icons/<id>.jpg   capas personalizadas
// O editor web (tools/theme-editor/index.html) gera esse pacote em .zip.

#include <string>
#include <vector>

namespace theme
{

inline const char* THEMES_DIR = "sdmc:/switch/switch-home/themes/";

// Pastas de tema com theme.ini.
std::vector<std::string> list();

// Pacote escolhido em Ajustes ("" = nenhum).
std::string active();
void setActive(const std::string& name);

// Aplica o tema base e as cores do pacote. Devolve se o tema e escuro.
bool apply(bool darkFallback);

// Claro/escuro escolhido em Ajustes (ou pela pagina do celular).
// Claro e Escuro ficam em theme.txt (como antes); Automatico em config.ini
// (theme_auto=1, theme_light_hour, theme_dark_hour; padrao 7h e 19h).
enum class Mode
{
    Light,
    Dark,
    Auto,
};
Mode mode();
bool isAuto(); // so le o config.ini (barato: o relogio pergunta a cada segundo)
void setMode(Mode mode);
int lightHour();
int darkHour();
void setHours(int light, int dark); // 0-23 cada
// Automatico: escuro nesta hora (0-23)?
bool darkAt(int hour);
// Escuro pedido agora (modo e relogio). Um pacote com base= ainda pode mandar mais.
bool wantDark();
// Proxima troca do automatico ("19:00"); vazio fora do automatico.
std::string nextChange();

// Arquivo do pacote se existir, senao o caminho padrao (pode nao existir).
std::string file(const std::string& relative, const std::string& fallback);

// Pasta de sons personalizados (do pacote ou /switch/switch-home/sounds/), ou "".
std::string soundsDir();

} // namespace theme
