#pragma once
// Ajustes pelo celular: servidor HTTP pequeno, no ar so enquanto a tela
// "Abrir no celular" estiver aberta. A pagina (romfs:/web/index.html) fala com
// /api/* levando o PIN no endereco (?pin=1234).
//
// Secoes da pagina hoje: Perfil (nome e foto so no Switch Home) e Tema.
// Para uma secao nova: uma rota /api/<secao> aqui e uma aba na pagina.

#include <functional>
#include <string>

namespace remote
{

inline constexpr int PORT = 8080;

// Chamados na thread do servidor: use brls::sync para mexer na tela.
struct Events
{
    std::function<void(const std::string& address)> ready; // "192.168.0.10:8080"
    std::function<void(const std::string& error)> failed; // o servidor parou
    std::function<void()> connected;                         // 1o pedido com o PIN certo
    std::function<void(const std::string& id, const std::string& what)> profileChanged; // what: "photo"/"name"/"reset"
    std::function<void()> themeChanged; // ja gravado: so reaplicar
};

// Abre a rede e o servidor numa thread propria. false se o anterior ainda esta fechando.
bool start(const std::string& pin, Events events);
// Pede para parar; nao espera (a thread fecha sozinha em ate ~5 s).
void stop();
// Fecha a thread se ela ja terminou (nao espera). Chame de tempos em tempos.
void reap();
// Thread rodando (ou ainda fechando).
bool active();
// Troca o PIN sem derrubar o servidor (zera as tentativas erradas).
void setPin(const std::string& pin);
// Usuario mostrado no topo da HOME (a pagina abre nele).
void setCurrentUser(const std::string& id);
// PIN novo de 4 digitos.
std::string makePin();

} // namespace remote
