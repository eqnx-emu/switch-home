#pragma once
// Homebrews > Loja: catalogo da Homebrew App Store (lista em grade com categorias,
// busca e ordem) e tela de detalhes com instalar, atualizar e remover.

#include "store.hpp"

#include <borealis.hpp>

#include <atomic>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace storeui
{
class StoreImage;

// Estado dividido entre a lista e a tela de detalhes (e as tarefas em segundo plano,
// que guardam uma copia do shared_ptr e conferem "alive" antes de mexer na tela).
struct Shared
{
    std::vector<store::Package> packages;
    std::time_t fetched = 0;
    bool changed        = false; // instalou ou removeu algo (a HOME recarrega ao sair)
    bool busy           = false; // instalando/removendo: uma operacao por vez

    // Fila de icones (o trabalhador roda fora da thread da tela).
    std::mutex lock;
    std::deque<std::string> queue;
    bool working = false;
    bool paused  = false; // detalhes abertos: a rede fica livre para banner e instalacao
    std::atomic<bool> cancel { false };
};
} // namespace storeui

class StoreActivity : public brls::Activity
{
  public:
    // openPackage: abre direto nos detalhes desse pacote (atualizar pela loja).
    // onChanged roda depois de fechar a loja se algo foi instalado ou removido.
    StoreActivity(std::string openPackage, std::function<void()> onChanged);
    ~StoreActivity() override;
    brls::View* createContentView() override;
    void onResume() override;

  private:
    static const int COLS  = 4;
    static const int ROWS  = 2;
    static const int CARDS = COLS * ROWS;
    static const int ICON_CACHE = 32; // texturas de icone na memoria

    struct Card
    {
        brls::Box* box          = nullptr;
        storeui::StoreImage* icon = nullptr;
        brls::Label* name       = nullptr;
        brls::Label* version    = nullptr;
        brls::Box* pill         = nullptr;
        brls::Label* pillText   = nullptr;
        brls::Label* author     = nullptr;
        int package             = -1; // indice em shared->packages
    };

    struct Icon
    {
        int texture   = 0;
        uint64_t used = 0;
    };

    std::string openPackage;
    std::function<void()> onChanged;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::shared_ptr<storeui::Shared> shared = std::make_shared<storeui::Shared>();

    bool loaded   = false;
    bool failed   = false; // catalogo nao abriu: A tenta de novo
    int category  = 0;
    int sort      = 0; // 0 downloads, 1 atualizados, 2 A-Z
    std::string query;
    std::vector<int> visible; // pacotes filtrados e ordenados
    int lastOpened = -1;      // pacote aberto nos detalhes (o foco volta para ele)
    int topRow = 0;

    std::unordered_map<std::string, Icon> icons;
    std::set<std::string> iconFailed;
    std::set<std::string> iconRequested;
    uint64_t iconClock = 0;

    brls::Box* root            = nullptr;
    std::vector<brls::Box*> chips;
    std::vector<brls::Label*> chipText;
    brls::Label* subtitle      = nullptr;
    brls::Label* searchText    = nullptr;
    brls::Label* message       = nullptr;
    brls::Box* grid            = nullptr;
    Card cards[CARDS];
    brls::Label* updatedNote   = nullptr;
    brls::Box* toastBox        = nullptr;
    brls::Label* toastLabel    = nullptr;
    size_t toastDelay          = 0;

    void load(bool force);
    void applyFilter(bool keepPosition);
    void fill();
    void focusCard(int slot);
    bool moveRows(int delta, int slot);
    void setCategory(int next);
    void cycleSort();
    void search();
    void openDetails(int package);
    void requestIcons();
    void pumpIcons();
    int iconFor(const std::string& name);
    void iconLoaded(const std::string& name, int texture);
    void trimIcons();
    void toast(const std::string& text);
    void refreshChips();
    std::string updatedText() const;
};
