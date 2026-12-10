#pragma once
// Tela "Configuracoes": internet, console, suspensao, atualizacoes, opcoes do Switch Home e informacoes.

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

struct SettingsContext
{
    std::vector<std::pair<std::string, uint64_t>> hosts; // jogos que podem hospedar homebrew
    std::function<bool()> isDark;
    std::function<void()> toggleTheme;
    std::function<void()> changed;      // alguma opcao do Switch Home mudou (sons, musica, fundo)
    std::function<void()> themeChanged; // pacote de tema trocado: reaplica as cores na hora
};

class SettingsActivity : public brls::Activity
{
  public:
    explicit SettingsActivity(SettingsContext context);
    // Cancela o aviso agendado (ele mexe na caixa que some junto com a tela).
    ~SettingsActivity() override { brls::cancelDelay(toastDelay); }
    brls::View* createContentView() override;

  private:
    struct Row
    {
        brls::Label* value = nullptr;
        std::function<std::string()> read;
    };

    SettingsContext context;
    std::vector<Row> rows;
    brls::Box* list         = nullptr;
    brls::View* firstRow    = nullptr;
    brls::Box* toastBox     = nullptr;
    brls::Label* toastLabel = nullptr;
    size_t toastDelay       = 0;

    void section(const std::string& title);
    void addRow(const std::string& title, std::function<std::string()> read, std::function<void()> action);
    void addToggle(const std::string& title, std::function<int()> get, std::function<void(bool)> set);
    void refresh();
    void toast(const std::string& text);

    void buildNetwork();
    void buildConsole();
    void buildSleep();
    void buildUpdates();
    void buildLock();
    void buildHome();
    void buildInfo();
};

// Painel de escolha (lista rolavel). onPick recebe o indice escolhido.
void chooseOption(const std::string& title, const std::vector<std::string>& options, int current,
    std::function<void(int)> onPick);

// Teclado do sistema. false se cancelado ou indisponivel.
bool askText(const std::string& header, const std::string& initial, int maxLength, std::string& out);
