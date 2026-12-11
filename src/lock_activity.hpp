#pragma once
// Tela de bloqueio (layout B): relogio e usuario a esquerda, software em pausa a direita,
// faixa inferior "Aperte A tres vezes para entrar".

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pin
{
class PinPad;
}

struct LockInfo
{
    std::string userName;
    std::vector<unsigned char> avatar; // JPEG do perfil (pode estar vazio)
    std::string pausedTitle;           // vazio: nada em pausa, lado direito fica vazio
    int pausedTexture = 0;             // capa (textura NVG da home; nao e dona)
    NVGcolor pausedColor = {};
    std::string pausedMonogram;
    std::function<std::string()> status; // texto "Wi-Fi ... Bateria ..." do topo
};

class LockActivity : public brls::Activity
{
  public:
    // resumeAfter: ao desbloquear escurece e chama onUnlock(this) sem sair da pilha
    // (o dono retoma o jogo e tira a tela quando a HOME voltar). Senao sai com fade
    // e chama onUnlock(nullptr).
    LockActivity(LockInfo info, bool resumeAfter, std::function<void(LockActivity*)> onUnlock);
    ~LockActivity() override;

    brls::View* createContentView() override;
    // Botao HOME: sai do bloqueio na hora. false se outra tela esta por cima dele.
    // Com PIN, so sai depois do PIN certo (o HOME e engolido e devolve true).
    bool unlockNow();
    // Comeca todo preto (bloqueio criado antes de dormir: a tela so "apaga").
    void setDark();
    // Ao acordar: o preto some e o bloqueio aparece.
    void reveal();
    // Saida pedida ha mais de 2 s e a tela ainda nao saiu da pilha (animacao travada).
    bool stuckLeaving() const;
    // Chamado quando volta ao topo da pilha ja desbloqueado (algo por cima saiu):
    // o dono tira a tela preta na hora.
    std::function<void(LockActivity*)> onBackOnTop;
    void onResume() override;
    // Ja escureceu e entregou o jogo ao dono (so falta sair da pilha).
    bool handedOff = false;

  private:
    LockInfo info;
    std::function<void(LockActivity*)> onUnlock;
    bool resumeAfter = false;
    brls::Animatable black;
    // Falso depois do destrutor: callbacks atrasados (animacao, sync) nao usam this.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    int avatarTexture = 0;
    int presses       = 0;
    bool unlocked     = false;
    uint64_t lastPress = 0;
    uint64_t unlockedAt = 0;
    uint64_t shownAt    = 0; // diagnostico: quando ficou visivel (createContentView/reveal)
    uint64_t lastTick   = 0;

    brls::Label* clock   = nullptr;
    brls::Label* date    = nullptr;
    brls::Label* status  = nullptr;
    class LockDots* dots = nullptr;
    // PIN ligado (lido ao montar a tela): teclado no lugar de "Aperte A tres vezes".
    bool pinMode          = false;
    bool pinPassed        = false;
    pin::PinPad* pinPad   = nullptr;

    // Ultima captura do Album atras da tela (config lock_capture, padrao ligado).
    class LockCapture* captureView = nullptr;
    int captureTexture             = 0;
    void loadCapture();

    void tick();
    void press();

    // Declarado por ultimo para ser destruido (e parado) primeiro.
    brls::RepeatingTimer timer;
};
