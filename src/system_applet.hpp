#pragma once

// Papel de HOME (System Applet): abrir/retomar/fechar jogos, botao HOME, energia,
// captura de tela e pausa da renderizacao quando outro programa esta na frente.
// Fora do modo HOME (rodando como .nro) tudo aqui vira no-op.

#include <cstdint>
#include <functional>
#include <string>
#include <switch.h>

namespace sysapp
{

struct Callbacks
{
    std::function<void(const std::string&)> toast; // aviso curto na tela
    std::function<void()> powerMenu;               // botao power segurado
    std::function<void()> appClosed;               // o jogo em segundo plano terminou
    std::function<void()> shown;                   // o HOME voltou a aparecer (jogo/applet saiu da frente)
    std::function<void()> hidden;                  // o HOME parou de desenhar (jogo/applet na frente)
    std::function<void(bool)> woke;                // console acordou (true: o jogo estava na frente)
    std::function<bool(bool)> sleeping;            // vai dormir (true: jogo na frente); true: mostrou o bloqueio
    std::function<bool()> homePressed;            // HOME com o HOME na frente; true: ja tratado (ex.: bloqueio)
    std::function<void()> sdRemoved;               // cartao SD removido
    std::function<void()> recordsChanged;          // lista de jogos mudou (cartucho, instalacao)
    std::function<void(Result)> gameCardFailed;    // cartucho nao montou
};

// true quando instalado no lugar do qlaunch.
bool isHome();

// Linha no applet.log do SD (diagnostico do ciclo HOME/jogo/bloqueio).
void log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Liga o laco proprio do borealis e prepara o applet. Chamar uma vez no inicio.
void init(const Callbacks& callbacks);

// Na base, continua no modo portatil: imagem na tela do console e nada na TV.
Result setAlwaysHandheld(bool on);

// Jogo em segundo plano (suspenso pelo HOME).
bool appRunning();
uint64_t runningProgramId();
// Jogo que ainda esta fechando (closeApplicationAsync), 0 se nenhum.
uint64_t closingProgramId();
// Jogo ou homebrew ainda fechando (closeApplicationAsync em andamento).
bool appClosing();

// Cria os saves do NACP que faltam (lento: pode rodar fora da thread da tela).
void prepareLaunch(uint64_t programId, const AccountUid* uid);
// Abre o jogo com o usuario escolhido (uid pode ser nulo). Chamar prepareLaunch antes.
Result launchApplication(uint64_t programId, const AccountUid* uid);
// Volta para o jogo que esta em segundo plano.
Result resumeApplication();
// Fecha o jogo em segundo plano (espera ate 20 s; termina um fechamento em andamento).
void closeApplication();
// Fecha sem travar a tela: o pump acompanha a saida e chama done(gone) na thread da
// tela, no quadro seguinte ao fim (gone=false: o processo seguia vivo mesmo depois do
// terminate). Sem jogo aberto, chama done(true) na hora.
// Durante o fechamento appRunning() ja responde false.
void closeApplicationAsync(std::function<void(bool)> done);

// Abre o applet do Album sem travar a tela. O Atmosphere troca esse applet pelo
// hbloader (hbmenu); com R segurado ele abre o Album de verdade.
Result openAlbumApplet();
// Editor de Mii, conexao com a internet e navegador (applets do sistema, sem travar a tela).
Result openMiiEdit();
Result openNetConnect();
Result openWebPage(const std::string& url);

// Traz o HOME para a frente (ex.: tela de bloqueio ao acordar com jogo aberto).
void bringToFront();
bool inForeground();

// Abre um .nro direto (ex.: sdmc:/switch/app.nro) com o carregador do Switch Home
// (loader/), no lugar do Album. Ao sair do homebrew, o HOME volta. So como HOME.
// args (opcional) vai depois do caminho na linha de comando do .nro (argv[1..]).
Result launchHomebrew(const std::string& nroPath, const std::string& args = "");
// Abre o .nro no lugar do jogo instalado hostId (memoria cheia, igual uLaunch).
// Fecha o que estiver aberto antes.
Result launchHomebrewAsApplication(const std::string& nroPath, uint64_t hostId, const AccountUid* uid,
    const std::string& args = "");
// Caminho do homebrew aberto como aplicativo (vazio se nenhum).
std::string runningHomebrew();

} // namespace sysapp
