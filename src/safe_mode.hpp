#pragma once

// Modo de seguranca automatico da HOME instalada (exefs.nsp no lugar do qlaunch).
//
// Cada boot conta uma tentativa em sdmc:/switch/switch-home/boot.ini; a HOME
// zera a conta quando fica de pe por STABLE_SECONDS. Se TRIES boots seguidos
// nao chegam la (a HOME caiu no comeco), no proximo boot:
//   1) se esta versao nunca ficou de pe e ha uma copia da anterior (.bak do OTA),
//      volta para ela;
//   2) senao, desliga o override (exefs.nsp -> exefs.nsp.off) e o console volta
//      ao HOME original da Nintendo.
// Nos dois casos grava sdmc:/switch/switch-home/MODO-SEGURANCA.txt e reinicia.
//
// Nao cobre falhas antes do main() (exefs.nsp corrompido, erro no userAppInit).
// So age rodando como NSO; como .nro nao faz nada.

namespace safemode
{

constexpr int TRIES          = 3;
constexpr int STABLE_SECONDS = 30;

constexpr const char* STATE_PATH  = "sdmc:/switch/switch-home/boot.ini";
constexpr const char* NOTICE_PATH = "sdmc:/switch/switch-home/MODO-SEGURANCA.txt";

// Chamar logo no inicio do main(), antes de montar o romfs. Pode reiniciar o console.
void onBoot();

// Zera a conta e marca a versao como estavel. onBoot ja agenda a chamada numa
// thread propria, STABLE_SECONDS depois do inicio (vale tambem com um jogo na frente).
// O mainLoop tambem chama (reserva se a thread nao abrir). Idempotente.
void markStable();

// Passos do boot antes do applet.log existir (o sysapp::log so grava depois do
// sysapp::init, dentro da HomeActivity). Grava em sdmc:/switch/switch-home/boot-trace.log;
// first=true recomeca o arquivo. So age rodando como NSO.
void bootTrace(const char* step, bool first = false);

} // namespace safemode
