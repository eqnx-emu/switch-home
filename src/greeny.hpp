#pragma once
// Conquistas do Greeny (github.com/JhondyDario/Greeny), opcional nas Configuracoes.
// So LE os arquivos que o Greeny grava em sdmc:/config/greeny/ (formato em INTEGRATIONS.md
// do Greeny). Nunca escreve neles e nao inclui nada do Greeny no Switch Home.
// Onde os dados aparecem, mostrar o credito CREDIT.

#include <cstdint>
#include <string>
#include <vector>

namespace greeny
{

inline const char* APP_PATH   = "sdmc:/switch/greeny.nro";
inline const char* CREDIT     = "Achievements by Greeny";
inline const char* CREDIT_URL = "github.com/JhondyDario/Greeny";

enum class Tier
{
    Bronze,
    Silver,
    Gold,
};

struct Achievement
{
    std::string id;
    std::string name;
    std::string desc;
    int points          = 10;
    Tier tier           = Tier::Bronze;
    bool unlocked       = false;
    bool verified       = false; // false: ja estava cumprida ao abrir o jogo (sem pontos)
    uint64_t unlockedAt = 0;     // posix
    bool hasProgress    = false;
    long long progress  = 0;
};

struct Summary
{
    int total       = 0;
    int unlocked    = 0;
    int points      = 0; // so conquistas verificadas contam pontos
    int totalPoints = 0;
    bool any() const { return total > 0; }
};

// Greeny instalado no cartao (pasta de dados ou app).
bool installed();
// Opcao ligada nas Configuracoes e Greeny instalado.
bool enabled();
void setEnabled(bool on);

// Resumo do jogo (cache pela data dos arquivos). Vazio se o jogo nao tem conquistas.
Summary summary(uint64_t programId);
// Lista completa na ordem do Greeny: desbloqueadas primeiro, depois as que faltam.
std::vector<Achievement> list(uint64_t programId);

} // namespace greeny
