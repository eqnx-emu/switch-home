#pragma once

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Uma entrada da home: jogo instalado (programId) ou homebrew .nro (nroPath).
struct HomeGame
{
    std::string title;
    std::string studio;
    std::string monogram;
    std::string nroPath;
    uint64_t programId = 0;
    NVGcolor color     = {};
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
    int  clockTick = 0;

    std::vector<HomeGame> games;
    std::vector<HomeGame> homebrews;

    std::string profileName;
    std::vector<unsigned char> avatar;

    brls::Label* clockLabel   = nullptr;
    brls::Label* dateLabel    = nullptr;
    brls::Label* batteryLabel = nullptr;
    brls::Label* profileLabel = nullptr;
    brls::Label* avatarMono   = nullptr;
    brls::Image* avatarImage  = nullptr;
    brls::Label* heroEyebrow  = nullptr;
    brls::Box* heroCover      = nullptr;
    brls::Image* heroImage    = nullptr;
    brls::Label* heroMono     = nullptr;
    brls::Label* heroTitle    = nullptr;
    brls::Label* heroStudio   = nullptr;
    brls::Box* rowBox         = nullptr;
    brls::Box* heroSection    = nullptr;
    brls::HScrollingFrame* rowScroll = nullptr;
    brls::Box* systemBox      = nullptr;
    brls::Box* systemFirstRow = nullptr;
    brls::Label* themeValue   = nullptr;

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

    brls::Box* makeCard(const HomeGame& game, size_t index, Tab tab);
    brls::Box* makeNavItem(const std::string& text, Tab tab);
    brls::Box* makeHint(const std::string& key, const std::string& text);
    brls::Box* makeKeyCap(const std::string& key);
    brls::Box* makeActionRow(const std::string& title, const std::string& value,
        std::function<void()> action, bool focusable, brls::Label** valueOut = nullptr);
};
