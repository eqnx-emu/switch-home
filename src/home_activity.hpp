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
    mutable uint64_t sizeBytes = 0;     // jogos: calculado so quando aparece no destaque
    mutable bool sizeKnown     = false;
    uint64_t playMinutes  = 0;
    uint64_t lastPlayed   = 0; // posix
    uint32_t launches     = 0;
    NVGcolor color        = {};
    std::vector<unsigned char> icon; // JPEG; liberado depois de virar textura
    int texture = 0;                 // textura NVG compartilhada (capa, destaque, opcoes)
    bool customChecked = false;      // ja procurou capa personalizada no cartao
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
    bool nsReady   = false;
    bool systemBuilt = false;
    uint64_t selectedUid[2] = {0, 0}; // usuario escolhido no seletor (prioridade)
    AccountUid currentUid   = {};     // usuario mostrado no topo; vai junto ao abrir jogos

    std::vector<HomeGame> games;
    std::vector<HomeGame> homebrews;

    std::string profileName;
    std::vector<unsigned char> avatar;

    brls::Label* clockLabel   = nullptr;
    brls::Label* dateLabel    = nullptr;
    brls::Label* batteryLabel = nullptr;
    brls::Label* networkLabel = nullptr;
    // Valores REDE/SINAL/IP do painel da aba Sistema (atualizados junto com o topo).
    brls::Label* netStatValue[3] = {nullptr, nullptr, nullptr};
    void fillNetStats();
    brls::Label* profileLabel = nullptr;
    brls::Label* avatarMono   = nullptr;
    brls::Image* avatarImage  = nullptr;
    brls::Label* heroEyebrow  = nullptr;
    brls::Box* heroCover      = nullptr;
    brls::View* heroIcon      = nullptr;
    brls::Label* heroMono     = nullptr;
    brls::Label* heroTitle    = nullptr;
    brls::Label* heroStudio   = nullptr;
    brls::Box* heroInfo       = nullptr;
    brls::Box* heroSection    = nullptr;
    brls::Box* rowArea        = nullptr;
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

    // Uma fileira por aba, montada uma vez (trocar de aba so troca a visibilidade).
    struct Row
    {
        brls::HScrollingFrame* scroll = nullptr;
        brls::Box* box                = nullptr;
    };
    Row rows[2];

    // Informacoes do destaque: caixas fixas, so o texto muda.
    struct Chip
    {
        brls::Box* box     = nullptr;
        brls::Label* label = nullptr;
        brls::Label* value = nullptr;
        brls::View* trophy = nullptr; // trofeu ao lado do valor (so no selo de conquistas)
        brls::Box* track  = nullptr; // barra de progresso (so no selo de conquistas)
        brls::Box* fill    = nullptr;
    };
    Chip heroChips[4];

    brls::Animatable tabAnim;

    // Declarado por ultimo para ser destruido (e parado) primeiro.
    brls::RepeatingTimer clockTimer;

    void loadGames();
    void loadHomebrews();
    void loadProfile();
    void scanHomebrewDir(const std::string& dir, int depth);
    void switchTab(Tab tab);
    void rebuildRow(Tab tab);
    Row& rowFor(Tab tab) { return rows[tab == Tab::Games ? 0 : 1]; }
    std::vector<HomeGame>& listFor(Tab tab) { return tab == Tab::Games ? games : homebrews; }
    void animateTab(bool forward);
    void ensureSize(const HomeGame& game);
    void freeTextures(std::vector<HomeGame>& list);
    std::string runningTitle() const;
    void startHomebrew(const std::string& path, const std::string& title);
    void runHomebrew(const std::string& path, const std::string& title);
    // Animacao "Abrindo X" (spinner na capa + faixa de baixo), depois a tela escurece
    // ate o preto e so entao o app abre. prepare (pode ser nulo) roda fora da thread
    // da tela durante a animacao; action roda na thread da tela, com a tela ja preta.
    void beginLaunch(const std::string& title, std::function<void()> prepare, std::function<void()> action);
    void finishLaunchStep();
    // Y: com jogo suspenso, fecha o jogo (com confirmacao); sem jogo, abre Sistema.
    void askCloseRunning();
    void refreshYHint();
    void onAppGone(); // jogo/homebrew fechou (sozinho ou pelo Y): rodape, destaque e USB
    brls::Label* yHintLabel    = nullptr;
    void endLaunch();
    void setLaunchDim(bool on);
    bool launching             = false;
    int launchSteps            = 0; // animacao minima + preparo: ao zerar, escurece e abre
    unsigned launchGen         = 0; // invalida passos de uma abertura cancelada
    std::function<void()> launchAction;
    brls::Animatable launchAnim;
    brls::Animatable curtainAnim;
    brls::View* curtain        = nullptr;
    // Item focado ao abrir: o borealis desenha o destaque por cima de tudo (ate da
    // cortina preta), entao ele fica escondido enquanto o app abre.
    brls::View* launchFocus    = nullptr;
    brls::Box* hintsLeftBox   = nullptr;
    brls::Box* hintsRightBox   = nullptr;
    brls::Box* launchStatus    = nullptr;
    brls::Label* launchLabel   = nullptr;
    void updateClock();
    void updateBattery();
    void updateNetwork();
    // Rede atual: tipo ("Wi-Fi", "Cabo", ""), SSID, sinal 0-3, IP. false se desconectado.
    bool readNetwork(std::string& type, std::string& ssid, int& strength, std::string& ip);
    void updateHero(const HomeGame& game);
    void launch(const HomeGame& game);

    void buildSystemTab();
    void openAlbum();
    void openHomebrew(const HomeGame& game);
    void openControllers();
    void openUserSelector();
    void toggleTheme(bool quiet = false);
    void applyThemeNow(bool dark);
    void closeRunningApp();
    void startGame(uint64_t programId, const std::string& title);
    void doSleep();
    void doReboot();
    void doShutdown();
    void confirmPower(bool reboot);
    void openPowerMenu(); // segurar o botao power: Descansar / Desligar / Reiniciar
    bool powerMenuOpen = false;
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
    // Lista de jogos mudou (cartucho, instalacao): recarrega quando a home estiver na frente.
    void reloadGames();
    bool gamesDirty = false;

    // Tela de bloqueio (boot e ao acordar). resumeAfter: volta ao jogo ao desbloquear.
    // dark: criado antes de dormir, comeca preto e so aparece ao acordar.
    void showLock(bool resumeAfter, bool dark = false);
    // Bloqueio que ja voltou ao jogo (ficou preto na pilha): sai quando a HOME volta.
    class LockActivity* lockLeaving = nullptr;
    void dropLeavingLock();
    void dropLeavingLockSoon(brls::Activity* lock, int tries);
    bool pendingToFront = false; // jogo aberto vai pro 1o lugar quando a HOME voltar ao topo
    void runningToFront(); // jogo/homebrew aberto vira o primeiro da fileira
    bool lockShown = false;
    class LockActivity* lockActivity = nullptr; // valido enquanto lockShown
    // Bloqueio marcado como aberto mas que ja saiu da pilha (ou travou saindo):
    // limpa o estado para o HOME e o power nao ficarem presos nele.
    bool lockStillUp();
    unsigned lockGen = 0; // so o bloqueio atual limpa o estado ao sair
    std::string statusText();

    void openSettings();
    // Painel rapido (botao -) e tela Desempenho (sys-clk) do jogo aberto.
    void openQuickPanel();
    void openPerformance();
    bool quickPanelOpen = false;
    void applyAudio(bool interactive);
    void openBrowser();
    void openMii();
    uint64_t hostGame() const;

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

    brls::Box* makeCard(const HomeGame& game, size_t index, Tab tab, bool movable = true);

    // Ordem propria e pastas (salvas em config.ini). Chave: id do jogo em hex ou caminho do .nro.
    static std::string keyFor(const HomeGame& game);
    static std::string tabCode(Tab tab) { return tab == Tab::Games ? "g" : "h"; }
    void applyOrder(Tab tab);
    void saveOrder(Tab tab);
    std::vector<std::string> folderNames(Tab tab);
    std::string folderOf(Tab tab, const std::string& key);
    void setFolder(Tab tab, const std::string& key, const std::string& folder);
    std::vector<size_t> folderMembers(Tab tab, const std::string& folder);
    brls::Box* makeFolderCard(const std::string& folder, Tab tab);
    void openFolder(const std::string& folder, Tab tab);
    void moveItem(size_t index, Tab tab, int delta);
    void chooseFolder(size_t index, Tab tab);
    void focusItem(Tab tab, size_t index);
    // A HOME e a tela do topo (sem paineis por cima)?
    bool onTop();
    // Tira o foco antes de destruir cartoes (so com a HOME no topo: com um painel
    // por cima o foco e dele, e o borealis esquece sozinho a view destruida).
    void dropFocus();
    // Foco no primeiro cartao da fileira; fileira vazia: foco na aba do topo.
    void focusRow(Tab tab);
    // Fecha os paineis por cima da home e depois roda then.
    void closeOverlays(std::function<void()> then, int tries = 40);
    brls::Box* makeNavItem(const std::string& text, Tab tab);
    brls::Box* makeHint(const std::string& key, const std::string& text);
    brls::Box* makeKeyCap(const std::string& key);
    brls::Box* makeTile(const std::string& title, const std::string& subtitle,
        std::function<void()> action, brls::Label** subtitleOut = nullptr);
    brls::Box* makeStat(const std::string& label, const std::string& value);
};
