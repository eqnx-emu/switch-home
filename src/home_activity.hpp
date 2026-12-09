#pragma once

#include <borealis.hpp>

#include <string>
#include <vector>

// Um jogo mostrado na home. Por enquanto a lista e de exemplo; a leitura dos
// jogos instalados no console entra depois.
struct HomeGame
{
    std::string title;
    std::string studio;
    std::string monogram;
    NVGcolor color;
};

// Tela principal do HOME, montada em codigo (sem XML) para ter relogio, fileira
// de jogos e destaque que muda com o foco.
class HomeActivity : public brls::Activity
{
  public:
    brls::View* createContentView() override;

  private:
    std::vector<HomeGame> games;

    brls::Label* clockLabel  = nullptr;
    brls::Label* dateLabel   = nullptr;
    brls::Box* heroCover     = nullptr;
    brls::Label* heroMono    = nullptr;
    brls::Label* heroTitle   = nullptr;
    brls::Label* heroStudio  = nullptr;

    // Declarado por ultimo para ser destruido (e parado) primeiro.
    brls::RepeatingTimer clockTimer;

    void updateClock();
    void updateHero(const HomeGame& game);
    brls::Box* makeCard(size_t index);
    brls::Box* makeHint(const std::string& key, const std::string& text);
    brls::Box* makeKeyCap(const std::string& key);
};
