#pragma once
// Sistema > Desempenho: clocks ao vivo (CPU/GPU/memoria), temperaturas e consumo via
// sys-clk, e perfil de clock do jogo aberto (ou temporario ate reiniciar), com
// predefinicoes que so usam clocks oficiais do console.

#include <borealis.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "sysclk.hpp"

// Resumo do perfil salvo de um jogo (painel Opcoes e destaque da home).
// mode: 0 portatil, 1 carregando, 2 na base.
namespace perfprofile
{
bool anySet(const sysclk::TitleProfiles& profiles);
bool modeSet(const sysclk::TitleProfiles& profiles, int mode);
// "Equilibrado", "Personalizado" ou "Padrao do jogo".
std::string presetName(const sysclk::TitleProfiles& profiles, int mode);
// "CPU 1224 · GPU 384 · Mem 1600" ou "o jogo decide".
std::string values(const sysclk::TitleProfiles& profiles, int mode);
// Le o perfil do jogo no sys-clk (abre e fecha a sessao). false: sys-clk fora ou erro.
bool read(uint64_t gameId, sysclk::TitleProfiles& out);
// Zera os 3 modos (padrao do jogo).
bool clear(uint64_t gameId);
} // namespace perfprofile

class PerformanceActivity : public brls::Activity
{
  public:
    // profileOnly: aberta pelo painel Opcoes de um jogo (fechado ou nao): so edita o
    // perfil salvo, sem o modo temporario.
    PerformanceActivity(uint64_t gameId, const std::string& gameName, bool profileOnly = false);
    ~PerformanceActivity() override;
    brls::View* createContentView() override;

    float fraction[3] = { 0, 0, 0 }; // barras ao vivo (desenho)

  private:
    uint64_t gameId;
    std::string gameName;
    bool profileOnly = false;
    bool connected = false;
    bool haveCtx   = false;
    bool profilesLoaded = false; // perfil do jogo lido do sys-clk (senao so temporario)
    sysclk::Context ctx {};
    sysclk::TitleProfiles profiles {};
    std::vector<uint32_t> options[3]; // Hz que o sys-clk aceita
    int mode       = 0;     // 0 portatil, 1 carregando, 2 na base
    bool temporary = false; // true: SetOverride (vale ate reiniciar)

    brls::Label* liveStatus  = nullptr;
    brls::Label* liveValue[3] = {};
    brls::Label* tempValue[3] = {};
    brls::Label* powerValue  = nullptr;
    brls::Box* chipRow       = nullptr;
    brls::Box* chips[3]      = {};
    brls::Label* chipText[3] = {};
    brls::Label* tempNote    = nullptr;
    brls::Label* eyebrow     = nullptr;
    brls::Label* title       = nullptr;
    brls::Label* note        = nullptr;
    brls::Box* rows[4]       = {};
    brls::Label* rowValue[4] = {};
    brls::Label* rowSide[4]  = {};
    brls::Label* warnLabel   = nullptr;
    brls::Label* hintXText   = nullptr;
    brls::Box* toastBox      = nullptr;
    brls::Label* toastLabel  = nullptr;
    size_t toastDelay        = 0;
    brls::RepeatingTimer timer;

    void refreshLive();
    void updateDetail();
    void updateChips();
    int profileIndex() const;
    bool handheldCap() const; // GPU limitada a 460,8 MHz (portatil sem carregar)
    std::vector<uint32_t> choices(int module) const; // 0 (padrao) + Hz validos
    uint32_t currentHz(int module) const;
    int matchPreset() const; // -1: personalizado
    uint32_t presetHz(int preset, int module) const;
    bool writeValues(const uint32_t hz[3]);
    void step(int row, int dir);
    void restoreDefault();
    void toggleTarget();
    void toast(const std::string& text);
};
