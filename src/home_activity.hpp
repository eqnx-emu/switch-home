#pragma once

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <switch.h>

#include "updater.hpp"

// Uma entrada da home: jogo instalado (programId) ou homebrew .nro (nroPath).
struct HomeGame
{
    std::string title;
    std::string studio;
    std::string monogram;
    std::string nroPath;
    std::string version;
    uint64_t programId    = 0;
    uint64_t sizeBytes    = 0;
    uint64_t playMinutes  = 0;
    uint64_t lastPlayed   = 0; // posix
    uint32_t launches     = 0;
    NVGcolor color        = {};
    std::vector<unsigned char> icon;
};

// Tela principal do HOME: abas de jogos, homebrews e sistema, relogio, destaque e foco.
class HomeActivity : public brls::Activity
{
  public:
    HomeActivity();
    ~HomeActivity() override;

    brls::View* createContentView() override;

  private:
    enum class Tab
    {
        Games,
        Homebrews,
        System,
    };

    Tab currentTab = Tab::Games;
    bool darkTheme = false;
    bool psmReady  = false;
    bool nifmReady = false;
    int  clockTick = 0;
    uint64_t selectedUid[2] = {0, 0}; // usuario escolhido no seletor (prioridade)

    std::vector<HomeGame> games;
    std::vector<HomeGame> homebrews;

    std::string profileName;
    std::vector<unsigned char> avatar;

    brls::Label* clockLabel   = nullptr;
    brls::Label* dateLabel    = nullptr;
    brls::Label* batteryLabel = nullptr;
    brls::Label* networkLabel = nullptr;
    brls::Label* profileLabel = nullptr;
    brls::Label* avatarMono   = nullptr;
    brls::Image* avatarImage  = nullptr;
    brls::Label* heroEyebrow  = nullptr;
    brls::Box* heroCover      = nullptr;
    brls::Image* heroImage    = nullptr;
    brls::Label* heroMono     = nullptr;
    brls::Label* heroTitle    = nullptr;
    brls::Label* heroStudio   = nullptr;
    brls::Box* heroInfo       = nullptr;
    brls::Box* rowBox         = nullptr;
    brls::Box* heroSection    = nullptr;
    brls::HScrollingFrame* rowScroll = nullptr;
    brls::Box* systemBox      = nullptr;
    brls::Box* systemFirstRow = nullptr;
    brls::Label* themeValue   = nullptr;
    brls::Label* updateValue  = nullptr;
    brls::Box* toastBox       = nullptr;
    brls::Label* toastLabel   = nullptr;
    size_t toastDelay         = 0;

    struct NavItem
    {
        brls::Box* wrap        = nullptr;
        brls::Label* label     = nullptr;
        brls::Box* underline   = nullptr;
    };
    NavItem navGamesItem;
    NavItem navHomebrewsItem;
    NavItem navSystemItem;

    // Declarado por ultimo para ser destruido (e parado) primeiro.
    brls::RepeatingTimer clockTimer;

    void loadGames();
    void loadHomebrews();
    void loadProfile();
    void scanHomebrewDir(const std::string& dir, int depth);
    void switchTab(Tab tab);
    void rebuildRow();
    void updateClock();
    void updateBattery();
    void updateNetwork();
    // Rede atual: tipo ("Wi-Fi", "Cabo", ""), SSID, sinal 0-3, IP. false se desconectado.
    bool readNetwork(std::string& type, std::string& ssid, int& strength, std::string& ip);
    void updateHero(const HomeGame& game);
    void launch(const HomeGame& game);

    void buildSystemTab();
    void openAlbum();
    void openControllers();
    void openUserSelector();
    void toggleTheme();
    void closeRunningApp();
    void doSleep();
    void doReboot();
    void doShutdown();
    void confirmPower(bool reboot);
    void showToast(const std::string& message);

    // Painel "Opcoes" (botao +) do jogo/homebrew focado, como o do HOME original.
    void openOptions(size_t index, Tab tab);
    // Dialogo Cancelar/confirmar. closeParent=true quando aberto sobre outro painel
    // (fecha os dois antes de rodar a acao).
    void confirmAction(const std::string& title, const std::string& note, const std::string& confirmText,
        bool closeParent, std::function<void()> onConfirm);
    void removeGame(uint64_t programId, const std::string& title, bool completely);
    void removeHomebrew(const std::string& path, const std::string& title);
    void startVerify(uint64_t programId, const std::string& title);
    void pollVerify();
    void reloadRow();

    // OTA pelo GitHub Releases (atualiza o HOME instalado: exefs.nsp + romfs.bin).
    void checkUpdate(bool interactive);
    void onUpdateChecked(const updater::Release& release, bool interactive);
    void runUpdate();
    updater::Release pendingUpdate;
    bool updateBusy = false;
    // Tarefas em segundo plano conferem isto antes de mexer na tela.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    // Verificacao de dados corrompidos em andamento.
    NsProgressAsyncResult verifyAsync = {};
    void* verifyBuffer   = nullptr;
    bool verifyRunning   = false;
    std::string verifyTitle;
    size_t verifyDelay   = 0;

    brls::Box* makeCard(const HomeGame& game, size_t index, Tab tab);
    brls::Box* makeNavItem(const std::string& text, Tab tab);
    brls::Box* makeHint(const std::string& key, const std::string& text);
    brls::Box* makeKeyCap(const std::string& key);
    brls::Box* makeTile(const std::string& title, const std::string& subtitle,
        std::function<void()> action, brls::Label** subtitleOut = nullptr);
    brls::Box* makeInfoChip(const std::string& label, const std::string& value);
    brls::Box* makeStat(const std::string& label, const std::string& value);
};
