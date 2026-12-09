#pragma once

#include <borealis.hpp>

#include <cstdint>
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

// Tela principal do HOME: abas de jogos e homebrews, relogio, destaque e foco.
class HomeActivity : public brls::Activity
{
  public:
    brls::View* createContentView() override;

  private:
    enum class Tab
    {
        Games,
        Homebrews,
    };

    Tab currentTab = Tab::Games;

    std::vector<HomeGame> games;
    std::vector<HomeGame> homebrews;

    brls::Label* clockLabel   = nullptr;
    brls::Label* dateLabel    = nullptr;
    brls::Label* heroEyebrow  = nullptr;
    brls::Box* heroCover      = nullptr;
    brls::Image* heroImage    = nullptr;
    brls::Label* heroMono     = nullptr;
    brls::Label* heroTitle    = nullptr;
    brls::Label* heroStudio   = nullptr;
    brls::Box* rowBox         = nullptr;

    struct NavItem
    {
        brls::Box* wrap        = nullptr;
        brls::Label* label     = nullptr;
        brls::Box* underline   = nullptr;
    };
    NavItem navGamesItem;
    NavItem navHomebrewsItem;

    // Declarado por ultimo para ser destruido (e parado) primeiro.
    brls::RepeatingTimer clockTimer;

    void loadGames();
    void loadHomebrews();
    void scanHomebrewDir(const std::string& dir, int depth);
    void switchTab(Tab tab);
    void rebuildRow();
    void updateClock();
    void updateHero(const HomeGame& game);
    void launch(const HomeGame& game);

    brls::Box* makeCard(const HomeGame& game, size_t index, Tab tab);
    brls::Box* makeNavItem(const std::string& text, Tab tab);
    brls::Box* makeHint(const std::string& key, const std::string& text);
    brls::Box* makeKeyCap(const std::string& key);
};
