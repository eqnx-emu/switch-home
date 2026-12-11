#pragma once

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <switch.h>

#include "shortcuts.hpp"
#include "sysclk.hpp"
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
    mutable bool sizePending   = false; // calculo do tamanho em segundo plano
    uint64_t playMinutes  = 0;
    uint64_t lastPlayed   = 0; // posix
    uint32_t launches     = 0;
    NVGcolor color        = {};
    std::vector<unsigned char> icon; // JPEG; liberado depois de virar textura
    int texture = 0;                 // textura NVG compartilhada (capa, destaque, opcoes)
    bool customChecked = false;      // ja procurou capa personalizada no cartao
    bool iconFailed    = false;      // decodificacao em segundo plano falhou: fica o monograma
    bool pinned        = false;      // atalho fixo (Equinox): sempre o primeiro, sem pasta nem ZL/ZR
    bool missing       = false;      // atalho de um app que nao esta no cartao: A oferece instalar
    // Atalho do shortcuts.ini (nroPath = "shortcut:<id>"): site ou .nro com argumentos.
    std::string shortcutId;          // vazio: jogo ou .nro de verdade
    bool site = false;               // atalho de site (target = endereco)
    std::string target;              // atalho: endereco ou caminho do .nro
    std::string args;                // atalho de homebrew: argumentos
    // Loja (nroPath = "store:loja"): cartao fixo que abre a Homebrew App Store.
    bool store = false;
    int storeUpdates   = 0; // do resumo da loja (so no cartao da Loja)
    int storeInstalled = 0;
    int storeCatalog   = 0;
    int64_t storeTime  = 0; // catalogo baixado em (posix; 0 = nunca)
    // Homebrew instalado pela loja: pacote, versao na loja e se ha atualizacao (selo ATUALIZAR).
    std::string storePackage;
    std::string storeVersion;
    bool storeUpdate = false;
};

// Quantos atalhos fixos (Loja, Equinox) abrem a fileira.
inline size_t pinnedCount(const std::vector<HomeGame>& list)
{
    size_t count = 0;
    while (count < list.size() && list[count].pinned)
        count++;
    return count;
}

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
    bool themeWanted = false; // ultimo claro/escuro pedido (o Automatico compara com o relogio)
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
    struct NetInfo
    {
        bool connected = false;
        std::string type, ssid, ip;
        int strength = 0;
    };
    NetInfo readNetInfo();
    void fillNetStats();                     // le a rede e preenche o painel
    void fillNetStats(const NetInfo& net);   // reaproveita uma leitura ja feita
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
    brls::Label* userValue    = nullptr; // subtitulo do bloco Usuario (nome mostrado)
    brls::Label* updateValue  = nullptr;
    brls::Label* statsValue   = nullptr;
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

    void loadProfile();
    void switchTab(Tab tab);
    void rebuildRow(Tab tab);
    Row& rowFor(Tab tab) { return rows[tab == Tab::Games ? 0 : 1]; }
    std::vector<HomeGame>& listFor(Tab tab) { return tab == Tab::Games ? games : homebrews; }
    void animateTab(bool forward);
    void ensureSize(const HomeGame& game); // sincrono (painel Opcoes)
    // Tamanho para o destaque, calculado fora da thread da tela (um por vez).
    void requestSize(const HomeGame& game);
    static uint64_t occupiedSize(uint64_t programId);
    bool sizeBusy          = false;
    uint64_t sizeWanted    = 0; // jogo em foco que pediu o tamanho durante outro calculo
    uint64_t heroProgramId = 0; // jogo mostrado no destaque agora
    std::string heroNroPath;    // homebrew mostrado no destaque agora
    // Capas: decodifica os icones (JPEG/PNG) numa thread de trabalho, um por vez,
    // e troca o monograma pela imagem quando fica pronto.
    void queueIcons();
    void applyIcon(Tab tab, uint64_t programId, const std::string& nroPath, std::shared_ptr<unsigned char> pixels,
        int width, int height);
    void showIcon(Tab tab, const HomeGame& game);
    bool iconBusy = false;
    void freeTextures(std::vector<HomeGame>& list);
    std::string runningTitle() const;
    // args: argumentos do atalho de homebrew (vazio = so o caminho, como no hbmenu).
    void startHomebrew(const std::string& path, const std::string& title, const std::string& args = "");
    void runHomebrew(const std::string& path, const std::string& title, const std::string& args = "");
    // Atalhos (shortcuts.ini): abrir site, criar a partir de um homebrew, apagar.
    void openSite(const std::string& url);
    void addShortcut(shortcuts::Shortcut shortcut);
    void deleteShortcut(const HomeGame& shortcut);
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
    brls::Box* yHint           = nullptr; // nas fileiras so aparece com jogo aberto ("Fechar jogo")
    brls::Box* plusHint        = nullptr; // "+ Opcoes": so na aba Sistema (faixa com no maximo 5 dicas)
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
    // Ultima captura do Album do jogo em destaque, atras do titulo (Ajustes: hero_capture).
    // Carrega 350 ms depois do foco parar; guarda as 3 ultimas texturas.
    class HeroCapture* heroCapture = nullptr;
    struct AlbumShot
    {
        CapsAlbumFileId file {};
        uint64_t size = 0;
    };
    struct CaptureTex
    {
        uint64_t programId = 0;
        int texture        = 0;
        std::string tag; // "CAPTURA · 3 DEZ"
    };
    std::unordered_map<uint64_t, AlbumShot> albumIndex; // jogo -> captura mais recente
    uint64_t albumIndexTime = 0;                        // posix da ultima leitura do Album
    std::vector<CaptureTex> captureCache;               // mais recente no fim
    uint64_t captureWanted = 0; // jogo que deveria mostrar a captura agora (0: nenhum)
    size_t captureDelay    = 0;
    bool captureBusy       = false;
    void refreshCapture();
    void loadCapture(uint64_t programId);
    void showCapture(const CaptureTex& capture);
    void hideCapture();
    // Perfil de desempenho (sys-clk) de cada jogo, para o selo DESEMPENHO do destaque.
    // Lido na primeira vez que o jogo aparece; apagado quando o perfil e editado.
    std::unordered_map<uint64_t, sysclk::TitleProfiles> perfCache;
    uint64_t perfRetryTick = 0; // sys-clk falhou: nao tenta de novo antes deste tick
    const sysclk::TitleProfiles* perfProfile(uint64_t programId);
    int perfMode(); // modo do console agora: 0 portatil, 1 carregando, 2 na base
    void launch(const HomeGame& game);
    // Atalho fixo do Equinox: baixa o Equinox.nro do GitHub quando ele nao esta no cartao.
    void askInstallEquinox();
    void installEquinox();
    bool equinoxInstalling = false;
    std::shared_ptr<std::atomic<bool>> equinoxCancel;
    brls::Label* aHintLabel = nullptr;

    void buildSystemTab();
    void openAlbum();
    void openHomebrew(const HomeGame& game);
    void openControllers();
    void openUserSelector();
    void openUserMenu();          // bloco Usuario: perfil, nome e foto
    void reloadProfile();         // rele nome/foto do usuario atual e atualiza o topo
    void refreshProfileView();
    void openPhoneLink();         // QR code da pagina de ajustes no celular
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
        bool closeParent, std::function<void()> onConfirm, const std::string& cancelText = "Cancelar",
        std::function<void()> onCancel = nullptr);
    void removeGame(uint64_t programId, const std::string& title, bool completely);
    void deleteGame(uint64_t programId, const std::string& title, bool completely);
    void removeHomebrew(const std::string& path, const std::string& title);
    void startVerify(uint64_t programId, const std::string& title);
    void pollVerify();
    void reloadRow(); // fecha o que estiver por cima e rele a aba atual em segundo plano
    // Lista de jogos mudou (cartucho, instalacao): recarrega quando a home estiver na frente.
    // Le numa thread de trabalho e troca a fileira na thread da tela (applyList).
    void reloadGames() { reloadList(Tab::Games); }
    void reloadList(Tab tab);
    void applyList(Tab tab, std::vector<HomeGame> list);
    // Passa textura, tamanho e estado da capa dos itens que nao mudaram para a lista
    // nova. Devolve true se a fileira continua igual (mesmos itens, na mesma ordem).
    bool mergeList(Tab tab, std::vector<HomeGame>& fresh);
    // Le os jogos instalados / os .nro sem tocar em membros (roda fora da thread da tela).
    static std::vector<HomeGame> collectGames(bool ready);
    static std::vector<HomeGame> collectHomebrews();
    struct ListLoad
    {
        bool dirty     = false; // mudou: recarrega quando a home estiver na frente
        int quietTicks = 0;     // segundos sem evento novo (agrupa rajadas do ns)
        bool loading   = false; // leitura em segundo plano em andamento
        bool redo      = false; // pedido de recarga chegou durante a leitura
        unsigned gen   = 0;     // muda a cada troca da lista (descarta leitura velha)
    };
    ListLoad loads[2];
    ListLoad& loadFor(Tab tab) { return loads[tab == Tab::Games ? 0 : 1]; }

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
    void openSettingsNow(); // sem a pergunta do PIN
    // Painel rapido (botao -) e tela Desempenho (sys-clk) do jogo aberto.
    void openQuickPanel();
    void openPerformance();
    bool quickPanelOpen = false;
    void applyAudio(bool interactive);
    void openBrowser();
    void openMii();
    void openStats();
    // Loja (Homebrew App Store): package abre direto nos detalhes desse pacote.
    void openStore(const std::string& package);
    // Uma vez por boot: atualiza o catalogo/resumo em segundo plano (selos da fileira).
    void refreshStoreSummary();
    bool storeRefreshed = false;
    void refreshStatsTile(); // Sistema > Estatisticas (historico de jogo)
    uint64_t hostGame() const;

    // OTA pelo GitHub Releases (atualiza o HOME instalado: exefs.nsp + romfs.bin).
    void checkUpdate(bool interactive);
    void onUpdateChecked(const updater::Release& release, bool interactive);
    void runUpdate();
    updater::Release pendingUpdate;
    std::string installedUpdate; // versao ja gravada pelo OTA, esperando reinicio
    bool pendingRebootPrompt = false; // OTA terminou com o bloqueio na tela
    bool pendingWhatsNew     = false; // novidades da versao esperando o desbloqueio
    void showRebootPrompt();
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

    // Ordenar e filtrar a fileira (botao X). Ordem e "so favoritos" ficam salvos
    // por aba (sort_g/h, favonly_g/h); a busca vale so ate fechar a HOME.
    enum class SortMode
    {
        Mine = 0,   // ordem propria (ZL/ZR, pastas)
        Recent,     // jogados recentemente
        MostPlayed, // mais tempo de jogo
        Alpha,      // A-Z
    };
    struct RowFilter
    {
        SortMode sort = SortMode::Mine;
        bool favOnly  = false;
        std::string search;
    };
    RowFilter filters[2];
    RowFilter& filterFor(Tab tab) { return filters[tab == Tab::Games ? 0 : 1]; }
    // Filtro ligado: fileira plana (sem pastas), sem ZL/ZR.
    bool filterActive(Tab tab)
    {
        const RowFilter& f = filterFor(tab);
        return f.sort != SortMode::Mine || f.favOnly || !f.search.empty();
    }
    std::vector<size_t> filteredIndices(Tab tab); // posicoes da lista, na ordem mostrada
    std::vector<std::string> favorites[2];        // chaves (keyFor) dos favoritos, por aba
    bool isFavorite(Tab tab, const HomeGame& game);
    void setFavorite(Tab tab, const std::string& key, bool on);
    void loadFilters();
    void saveFilter(Tab tab);
    void clearFilter(Tab tab);
    void openFilterSheet();
    void refreshFilterBar();
    void focusEntry(Tab tab, uint64_t programId, const std::string& nroPath);
    void applyFilterNow(Tab tab); // refaz a fileira, foco no primeiro e destaque (HOME no topo)
    brls::Box* filterBar       = nullptr; // "MAIS JOGADOS · SO FAVORITOS · 3 de 42" sob as abas
    brls::Label* filterLabel   = nullptr;
    brls::Label* filterCount   = nullptr;
    brls::Box* moveHint        = nullptr; // "ZL ZR Mover" some com filtro ligado
    brls::Box* xHint           = nullptr; // some na aba Sistema
    brls::Label* xHintLabel    = nullptr;
    brls::Box* clearHint       = nullptr; // "B Limpar"

    // Ordem propria e pastas (salvas em config.ini). Chave: id do jogo em hex ou caminho do .nro.
    static std::string keyFor(const HomeGame& game);
    static std::string tabCode(Tab tab) { return tab == Tab::Games ? "g" : "h"; }
    void applyOrder(Tab tab);
    void saveOrder(Tab tab);
    std::vector<std::string> folderNames(Tab tab);
    std::string folderOf(Tab tab, const std::string& key);
    // chave -> pasta, lida uma vez (para lacos sobre a fileira inteira).
    std::unordered_map<std::string, std::string> folderMap(Tab tab);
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
