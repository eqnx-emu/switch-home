#pragma once
// Sistema > Estatisticas: numeros de todo o historico de jogo do console (pdm:qry),
// sem recorte por ano. Console (todos os perfis) ou so o perfil atual (L/R).

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <switch.h>

namespace stats
{
// 1284 -> "1.284" (pt) ou "1,284" (en).
std::string thousands(uint64_t value);

// Jogo instalado que entra no ranking (copiado da HOME: nada de texturas compartilhadas).
struct Game
{
    uint64_t programId = 0;
    std::string title;
    std::string monogram;
    NVGcolor color = {};
};

// Totais de um escopo (console ou perfil).
struct Totals
{
    bool ok           = false;
    uint64_t minutes  = 0;
    uint32_t played   = 0; // jogos com tempo ou aberturas
    uint64_t sessions = 0; // aberturas
    uint64_t since    = 0; // posix do primeiro registro (0: nenhum)
    std::vector<std::pair<size_t, uint64_t>> top; // indice em games, minutos (maior primeiro)
};

struct Report
{
    Totals scope[2];          // 0 console, 1 perfil atual
    bool eventsOk       = false;
    float dayMinutes[14] = {}; // ultimos 14 dias, o ultimo e hoje
    int64_t today       = 0;   // dia (dias desde 1970) de hoje
    int favDay          = -1;  // 0 domingo .. 6 sabado
    int bestHour        = -1;  // inicio da janela de 3 h com mais jogo
    int streak          = 0;   // maior sequencia de dias seguidos com jogo
};

// Le tudo (pode demorar: roda fora da thread da tela).
Report collect(const std::vector<Game>& games, AccountUid uid);
} // namespace stats

class StatsActivity : public brls::Activity
{
  public:
    StatsActivity(std::vector<stats::Game> games, AccountUid uid, std::function<void(uint64_t)> onOpen);
    ~StatsActivity() override;
    brls::View* createContentView() override;

  private:
    static const int RANK_ROWS = 6;

    std::vector<stats::Game> games;
    AccountUid uid;
    std::function<void(uint64_t)> onOpen;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    bool loaded = false;
    int scope   = 0; // 0 console, 1 perfil atual
    stats::Report report;

    brls::Box* scopeChip[2]      = {};
    brls::Label* scopeText[2]    = {};
    brls::Label* bigValue[4]     = {};
    brls::Label* bigUnit[4]      = {};
    brls::Box* rankRow[RANK_ROWS] = {};
    brls::Label* rankPos[RANK_ROWS]  = {};
    brls::Box* rankSquare[RANK_ROWS] = {};
    brls::Label* rankMono[RANK_ROWS] = {};
    brls::Label* rankName[RANK_ROWS] = {};
    brls::Label* rankHours[RANK_ROWS] = {};
    float rankShare[RANK_ROWS]   = {};
    brls::View* rankBar[RANK_ROWS] = {};
    uint64_t rankId[RANK_ROWS]   = {};
    brls::Label* chartTitle      = nullptr;
    brls::Label* chartStart      = nullptr;
    brls::Label* chartEnd        = nullptr;
    float chartValues[14]        = {};
    brls::Label* factValue[3]    = {};
    brls::Box* toastBox          = nullptr;
    brls::Label* toastLabel      = nullptr;
    size_t toastDelay            = 0;

    void fill();
    void setScope(int next);
    void openRow(int row);
    void toast(const std::string& text);
};
