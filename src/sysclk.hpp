#pragma once
// Cliente minimo do sys-clk (servico "sys:clk", API 4 / sys-clk 2.0.x).
// So conecta se o modulo estiver rodando: smGetService travaria esperando o servico.

#include <cstdint>
#include <vector>

namespace sysclk
{
enum Module : uint32_t
{
    CPU = 0,
    GPU = 1,
    MEM = 2,
};
constexpr int MODULES = 3;

enum Profile : uint32_t
{
    Handheld                 = 0,
    HandheldCharging         = 1,
    HandheldChargingUSB      = 2,
    HandheldChargingOfficial = 3,
    Docked                   = 4,
};
constexpr int PROFILES = 5;

// Mesmo layout do SysClkContext (alinhamento natural, 88 bytes).
struct Context
{
    uint8_t enabled;
    uint64_t applicationId;
    uint32_t profile;
    uint32_t freqs[3];         // Hz pedido
    uint32_t realFreqs[3];     // Hz medido
    uint32_t overrideFreqs[3]; // Hz temporario (0 = nenhum)
    uint32_t temps[3];         // mili graus C: chip, placa, carcaca
    int32_t power[2];          // mW: agora, media
    uint32_t ramLoad[2];
};

// MHz por [perfil * 3 + modulo]; 0 = padrao do jogo.
struct TitleProfiles
{
    uint32_t mhz[PROFILES * MODULES];
};

bool running();
bool open();  // false: nao esta rodando ou versao de API diferente. Contado: um close() por open() que deu certo.
void close();
uint32_t apiVersion(); // ultima versao lida (0 se nao leu)

bool getContext(Context& out);
bool getProfiles(uint64_t tid, TitleProfiles& out);
bool setProfiles(uint64_t tid, const TitleProfiles& profiles);
bool setOverride(Module module, uint32_t hz); // hz 0 tira o temporario
std::vector<uint32_t> freqList(Module module); // Hz
} // namespace sysclk
