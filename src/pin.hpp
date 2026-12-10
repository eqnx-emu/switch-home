#pragma once
// PIN da tela de bloqueio (item 7). Desligado por padrao. Fica so como hash no
// config.ini (lock_pin = tamanho:sha256). Esqueceu: apagar a linha lock_pin pelo PC/FTP.
// E uma trava de sala, nao um cofre: quem tem o cartao SD tira o PIN.

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <string>

namespace pin
{

bool isSet();
int length(); // 0 sem PIN
bool matches(const std::string& digits);
void save(const std::string& digits);
void clear();

// "Pedir PIN tambem ao abrir os Ajustes".
bool askInSettings();
void setAskInSettings(bool on);

// 5 erros seguidos (em qualquer tela de PIN) -> espera 30 s.
int waitSeconds();     // > 0 enquanto espera
int registerFailure(); // tentativas que sobram antes da espera (0 = espera comecou)
void registerSuccess();

// Caixa "DIGITE O PIN": bolinhas, aviso e teclado 3x4 (direcional + A, ou toque).
class PinPad : public brls::Box
{
  public:
    enum class Mode
    {
        Check,  // confere com o PIN salvo (sozinho ao completar o tamanho)
        Create, // novo PIN: digita, OK, confirma de novo
    };

    PinPad(Mode mode, const std::string& subtitle);
    ~PinPad() override;

    // Check: chamado com o PIN certo. Create: com o PIN novo ja confirmado.
    std::function<void(const std::string&)> onDone;
    // Opcional: false ignora as teclas (ex.: bloqueio ainda escuro).
    std::function<bool()> canType;

    // Nada digitado e sem aviso de erro na tela (B entao sai, em vez de apagar).
    bool empty() const { return digits.empty() && !errorShown; }
    void erase();
    void reset(); // limpa digitos e aviso (ao reaparecer)

  private:
    Mode mode;
    std::string digits;
    std::string firstEntry; // Create: o PIN da primeira vez, esperando a confirmacao
    bool errorShown = false;
    bool waitShown  = false; // aviso "Muitas tentativas" na tela

    brls::Label* title   = nullptr;
    brls::Label* message = nullptr;
    class PinDots* dots  = nullptr;
    brls::View* keys[12] = {};
    brls::RepeatingTimer waitTimer;

    void press(int key); // 0-9, 10 = Apagar, 11 = OK
    void typeDigit(int digit);
    void submit();
    void showError(const std::string& text);
    void showInfo(const std::string& text);
    void updateDots();
    void updateWait();
    int maxDigits() const;
};

// Tela cheia so com o PIN (Ajustes, trocar/tirar o PIN, definir o novo).
// B apaga; com nada digitado, volta e chama onResult(false, "").
class PinPromptActivity : public brls::Activity
{
  public:
    PinPromptActivity(PinPad::Mode mode, const std::string& heading, const std::string& subtitle,
        std::function<void(bool, const std::string&)> onResult);
    brls::View* createContentView() override;

  private:
    PinPad::Mode mode;
    std::string heading;
    std::string subtitle;
    std::function<void(bool, const std::string&)> onResult;
    bool finished = false;

    void finish(bool ok, const std::string& digits);
};

} // namespace pin
