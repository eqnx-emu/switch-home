// Switch Home - substituto do HOME menu (launcher) para Atmosphere.
// Base: borealis (UI) sobre libnx.

#include <cstdio>
#include <malloc.h>
#include <stdlib.h>

#include <switch.h>

#include <borealis.hpp>

#include "home_activity.hpp"
#include "i18n.hpp"
#include "safe_mode.hpp"
#include "system_applet.hpp"
#include "updater.hpp"

#include <exception>

// Como exefs.nsp do qlaunch, somos o System Applet (o HOME). Sem isto o libnx
// abre o proxy de Application, o am recusa e o boot aborta com 2345-0031
// (InitFail_AM). Rodando como NRO o hbloader sobrescreve este valor.
extern "C" {
AppletType __nx_applet_type = AppletType_SystemApplet;

extern char* fake_heap_start;
extern char* fake_heap_end;
}

namespace
{
// Memoria do HOME. O qlaunch divide o grupo "applet" com o overlayDisp (barra de
// volume, menu de segurar o power) e os applets (Album, teclado, navegador, o
// carregador de homebrew). O padrao do libnx pega TUDO o que sobra: o overlayDisp
// nao abria (2001-0132, limite de recurso) e o sistema derrubava jogos. Igual ao
// uLaunch, o HOME fica com uma fatia fixa.
// Com 128 MB o Album (photoViewer) ficava sem memoria e caia ao abrir (2168-0002).
const u64 HEAP_CAP     = 72ull << 20; // log no console: pico de 46 MB com a biblioteca cheia
const u64 HEAP_RESERVE = 2ull << 20;
u64 g_poolTotal        = 0;
u64 g_poolUsedAtStart  = 0;
u64 g_heapSize         = 0;
}

extern "C" void __libnx_initheap(void)
{
    void* addr  = nullptr;
    size_t size = 0;
    if (envHasHeapOverride()) // rodando como .nro: o hbloader ja deu a memoria
    {
        addr = envGetHeapOverrideAddr();
        size = envGetHeapOverrideSize();
    }
    else
    {
        svcGetInfo(&g_poolTotal, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&g_poolUsedAtStart, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        u64 available = g_poolTotal > g_poolUsedAtStart + HEAP_RESERVE ? g_poolTotal - g_poolUsedAtStart - HEAP_RESERVE : 0;
        size          = (available < HEAP_CAP ? available : HEAP_CAP) & ~0x1FFFFFull;
        // Heap 0 "funciona" no svcSetHeapSize e o primeiro malloc falha longe daqui, com um
        // erro que nao diz nada. Para logo, com o erro de heap do libnx.
        if (size == 0 || R_FAILED(svcSetHeapSize(&addr, size)))
            diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_HeapAllocFailed));
    }
    g_heapSize      = size;
    fake_heap_start = (char*)addr;
    fake_heap_end   = (char*)addr + size;
}

namespace
{
// Grava em /switch/switch-home/memory.log quanto o HOME usa, para ajustar HEAP_CAP.
void logMemory(const char* tag)
{
    struct mallinfo info = mallinfo();
    u64 used = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    FILE* file = std::fopen("sdmc:/switch/switch-home/memory.log", "a");
    if (!file)
        return;
    std::fprintf(file, "%s: pool=%lluMB processo=%lluMB heap=%lluMB malloc_pico=%dMB malloc_agora=%dMB\n", tag,
        (unsigned long long)(g_poolTotal >> 20), (unsigned long long)(used >> 20), (unsigned long long)(g_heapSize >> 20),
        info.arena >> 20, info.uordblks >> 20);
    std::fclose(file);
}
}

namespace
{
// Simbolos dos botoes (fonte NintendoExt do sistema) para as dicas. O borealis tenta carregar
// no init, mas como HOME o pl:u falhou (0xE401). Tenta de novo aqui, ja com o sistema de pe.
// O pl fica aberto ate o fim: a fonte e lida direto da memoria compartilhada dele.
void loadSystemIcons()
{
    if (brls::Application::getFont(brls::FONT_SWITCH_ICONS) != brls::FONT_INVALID)
        return;
    Result initRc = plInitialize(PlServiceType_User);
    PlFontData font {};
    Result fontRc = R_SUCCEEDED(initRc) ? plGetSharedFontByType(&font, PlSharedFontType_NintendoExt) : initRc;
    bool loaded   = R_SUCCEEDED(fontRc) && brls::Application::loadFontFromMemory(brls::FONT_SWITCH_ICONS, font.address, font.size, false);
    if (!loaded)
        sysapp::log("icones: pl init=0x%x fonte=0x%x", (unsigned)initRc, (unsigned)fontRc);
    if (R_SUCCEEDED(initRc) && !loaded)
        plExit();
}
}

// Se a HOME cair cedo, o am cai junto e nao sobra relatorio da HOME: a ultima
// linha do boot-trace.log diz onde parou.
using safemode::bootTrace;

int main(int argc, char* argv[])
{
    bootTrace("main", true);
    // Recursos (fontes, shaders): no .nro vem do romfs do proprio arquivo.
    // Instalado como HOME (exefs.nsp no lugar do qlaunch) o romfs do processo e o
    // do qlaunch original; troca pelo romfs.bin que o Release/OTA coloca no cartao.
    // Conta o boot; depois de varias quedas seguidas volta a versao anterior ou ao
    // HOME original e reinicia (ver safe_mode.hpp).
    safemode::onBoot();
    bootTrace("safemode ok");

    if (!envIsNso())
        romfsInit();
    else
    {
        romfsExit();
        updater::recoverInterruptedInstall();
        bootTrace("recover ok");
        // Cai para romfs.bin.bak se o principal faltar ou estiver ruim (OTA interrompido).
        if (!updater::mountInstalledRomfs())
            brls::Logger::error("romfs.bin ausente em {}", updater::ROMFS_PATH);
        bootTrace("romfs ok");
    }

    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);

    // Diagnostico: erros do borealis e excecoes nao tratadas vao para o applet.log
    // (como HOME nao ha console; se a HOME cair, o am cai junto com 2128-0100).
    brls::Logger::getLogEvent()->subscribe([](std::chrono::system_clock::time_point, brls::LogLevel level, std::string text)
        {
            if (level <= brls::LogLevel::LOG_WARNING)
                sysapp::log("borealis: %s", text.c_str());
        });
    std::set_terminate([]
        {
            const char* what = "desconhecida";
            try
            {
                if (auto current = std::current_exception())
                    std::rethrow_exception(current);
            }
            catch (const std::exception& e)
            {
                what = e.what();
                sysapp::log("excecao nao tratada: %s", what);
            }
            catch (...)
            {
                sysapp::log("excecao nao tratada: %s", what);
            }
            bootTrace("excecao nao tratada");
            std::abort();
        });

    // Application::init() cria a plataforma e carrega traducoes/threads (nao chamar antes).
    if (!brls::Application::init())
    {
        brls::Logger::error("Nao foi possivel iniciar o borealis");
        return EXIT_FAILURE;
    }
    bootTrace("borealis ok");

    brls::Application::createWindow("Switch Home");

    // O HOME nao deve fechar com START: o usuario so sai pelo proprio sistema.
    brls::Application::setGlobalQuit(false);

    // Parado na HOME (sem tecla, animacao ou mudanca) nao redesenha a 60 fps:
    // so quando algo muda, ou 1x por segundo (patch do borealis).
    brls::Application::setIdleRendering(true);

    // Borda de foco de 4 px na cor da tinta do tema (ver theme::apply).
    brls::getStyle().addMetric("brls/highlight/stroke_width", 4.0f);

    // Fontes do visual (copiadas em romfs-src/fonts). Sem elas, o borealis usa a fonte padrao.
    const std::string resources = BRLS_RESOURCES;
    brls::Application::loadFontFromFile("switch-home/display", resources + "fonts/big_shoulders_900.ttf");
    brls::Application::loadFontFromFile("switch-home/display-bold", resources + "fonts/big_shoulders_700.ttf");
    brls::Application::loadFontFromFile("switch-home/text", resources + "fonts/hanken_grotesk_600.ttf");
    brls::Application::loadFontFromFile("switch-home/text-bold", resources + "fonts/hanken_grotesk_700.ttf");

    i18n::language(); // decide o idioma uma vez, antes de montar a HOME e das threads

    bootTrace("icones");
    loadSystemIcons();
    bootTrace("fontes ok");
    brls::Application::pushActivity(new HomeActivity());
    bootTrace("home ok");

    std::remove("sdmc:/switch/switch-home/memory.log");
    logMemory("inicio");
    u64 start   = armGetSystemTick();
    int checked       = 0;
    bool stableMarked = false;
    while (brls::Application::mainLoop())
    {
        // Depois de carregar capas (20 s) e depois de uso (3 min).
        u64 seconds = armTicksToNs(armGetSystemTick() - start) / 1000000000ull;
        if ((checked == 0 && seconds >= 20) || (checked == 1 && seconds >= 180))
            logMemory(checked++ == 0 ? "20s" : "3min");
        // Reserva da thread do modo de seguranca (se ela nao abriu, a conta zera aqui).
        if (!stableMarked && seconds >= (u64)safemode::STABLE_SECONDS)
        {
            stableMarked = true;
            safemode::markStable();
        }
    }

    sysapp::log("loop principal terminou (a HOME vai sair)");
    return EXIT_SUCCESS;
}
