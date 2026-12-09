// Ciclo de vida do HOME como System Applet, no mesmo fluxo do qlaunch/uLaunch.

#include "system_applet.hpp"
#include "ecs_server.hpp"
#include "updater.hpp"
#include "../loader/loader_input.h"

#include <borealis/core/logger.hpp>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <switch/applets/album_la.h>
#include <switch/applets/libapplet.h>
#include <switch/applets/mii_la.h>
#include <switch/applets/web.h>

extern "C" bool (*brls_switch_main_loop_hook)(void);

namespace sysapp
{
namespace
{

// Mensagens que o am manda para o System Applet (nem todas tem nome no libnx).
enum : u32
{
    MsgChangeIntoForeground     = 1,
    MsgChangeIntoBackground     = 2,
    MsgExit                     = 4,
    MsgApplicationExited        = 6,
    MsgHomeShort                = 20,
    MsgPowerShort               = 22,
    MsgPowerMiddle              = 23,
    MsgPowerLong                = 24,
    MsgFinishedSleepSequence    = 26,
    MsgAutoPowerDown            = 29,
    MsgSdCardRemoved            = 33,
    MsgCaptureShort             = 90,
    MsgScreenShotTaken          = 92,
};

// Cabecalho das mensagens do canal geral ("SAMS").
struct GeneralHeader
{
    u32 magic;
    u32 unk;
    u32 msg;
    u32 unk2;
};
const u32 SAMS_MAGIC = 0x534D4153;
enum : u32
{
    GeneralRequestHomeMenu = 2,
    GeneralSleep           = 3,
    GeneralShutdown        = 5,
    GeneralReboot          = 6,
};

// Parametro de lancamento com o usuario ja escolhido (o jogo nao pergunta de novo).
struct SelectedUserArgument
{
    u32 magic;
    u8 unk1;
    u8 pad[3];
    AccountUid uid;
    u8 unused[0x70];
};
static_assert(sizeof(SelectedUserArgument) == 0x88, "SelectedUserArgument");
const u32 SELECTED_USER_MAGIC = 0xC79497CA;

Callbacks g_callbacks;
bool g_home        = false;
bool g_foreground  = true;

AppletApplication g_app = {};
bool g_appOpen          = false;
u64 g_exitRecheckUntil  = 0; // tick ate quando o pump reconfere se o jogo saiu
u64 g_appId             = 0;
std::string g_appNro;          // homebrew rodando no lugar do jogo g_appId (vazio = jogo de verdade)

AppletHolder g_holder = {};
bool g_holderOpen     = false;
bool g_holderLoader   = false; // o applet aberto e o nosso carregador de homebrew

Event g_generalEvent = {};
bool g_generalReady  = false;

u64 g_captureTick    = 0; // botao de captura apertado e ainda sem resposta do sistema

bool g_pmReady       = false; // pm:dmnt aberto (confere se o jogo ainda existe)

bool g_sleeping      = false; // dormir pedido; acordar avisa a tela (bloqueio)
bool g_appWasFront   = false; // jogo estava na frente quando o console dormiu
u64 g_sleepAt        = 0;     // dormir adiado (tick do pedido) ate o bloqueio aparecer

// Eventos do ns: lista de jogos mudou (cartucho entrou/saiu, instalacao) e falha do cartucho.
Event g_recordEvent  = {};
bool g_recordReady   = false;
Event g_gcFailEvent  = {};
bool g_gcFailReady   = false;

// Registro curto do ciclo do jogo no SD (diagnostico de "jogo fechou sozinho").
Mutex g_traceLock; // o log do borealis tambem escreve aqui, de outras threads

void trace(const char* fmt, ...)
{
    mutexLock(&g_traceLock);
    FILE* f = std::fopen("sdmc:/switch/switch-home/applet.log", "a");
    if (!f)
    {
        mutexUnlock(&g_traceLock);
        return;
    }
    std::fprintf(f, "%8.2f ", armTicksToNs(armGetSystemTick()) / 1e9);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(f, fmt, args);
    va_end(args);
    std::fputc('\n', f);
    std::fclose(f);
    mutexUnlock(&g_traceLock);
}

// O processo do jogo ainda existe? Sem pm:dmnt assume que sim (nao fecha por engano).
bool appProcessAlive()
{
    if (!g_pmReady)
        return true;
    u64 pid = 0;
    return R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid));
}

void toast(const std::string& text)
{
    if (g_callbacks.toast)
        g_callbacks.toast(text);
}

void releaseApp()
{
    if (!g_appOpen)
        return;
    trace("releaseApp %016lx", g_appId);
    appletApplicationClose(&g_app);
    if (!g_appNro.empty())
        ecs::cancel(g_appId); // limpeza: o ldr ja soltou ao criar o processo
    g_appNro.clear();
    g_app     = {};
    g_appOpen = false;
    g_appId   = 0;
    g_exitRecheckUntil = 0;
}

// Pede a tela. O HOME so volta a desenhar quando o sistema confirma
// (ChangeIntoForeground): desenhar antes disso trava a thread da tela quando o
// sistema nao entrega a tela (ex.: power apertado com o jogo na frente), e ai
// nenhuma mensagem e mais lida (HOME e power param de responder).
u64 g_fgRequestAt  = 0;
u64 g_sleepPending = 0;     // dormir esperando a tela para mostrar o bloqueio antes
bool g_wakePending = false; // acordou com o jogo na frente: bloqueio quando a tela vier

void takeForeground()
{
    trace("pede frente");
    appletRequestToGetForeground();
    g_fgRequestAt = armGetSystemTick();
}

void lockThenSleep()
{
    g_sleepPending = 0;
    // A tela de bloqueio entra ANTES de dormir: assim, ao acordar, o jogo nao
    // aparece por um instante antes do bloqueio. Espera alguns quadros para ela
    // ser desenhada e so entao pede o sono.
    if (g_callbacks.sleeping && g_callbacks.sleeping(g_appWasFront))
    {
        g_sleepAt = armGetSystemTick();
        return;
    }
    appletStartSleepSequence(true);
}

void startSleep()
{
    if (g_sleepAt || g_sleepPending)
        return; // ja vai dormir
    g_sleeping    = true;
    g_appWasFront = g_appOpen && !g_foreground && !g_holderOpen;
    trace("sleep fg=%d app=%d holder=%d", g_foreground, g_appOpen, g_holderOpen);
    if (!g_callbacks.sleeping || g_holderOpen)
    {
        appletStartSleepSequence(true);
        return;
    }
    if (!g_foreground)
    {
        g_sleepPending = armGetSystemTick();
        takeForeground();
        return;
    }
    lockThenSleep();
}

// Fallback do botao de captura: copia a tela e grava no Album.
void captureScreen()
{
    const size_t size = 1280 * 720 * 4;
    void* buffer      = memalign(0x1000, size);
    if (!buffer)
        return;
    Result rc = capsscInitialize();
    if (R_SUCCEEDED(rc))
    {
        rc = capsscCaptureRawImageWithTimeout(buffer, size, ViLayerStack_Default, 1280, 720, 1, 0, 100000000);
        capsscExit();
    }
    if (R_SUCCEEDED(rc))
    {
        rc = capssuInitialize();
        if (R_SUCCEEDED(rc))
        {
            CapsApplicationAlbumEntry entry = {};
            rc = capssuSaveScreenShot(buffer, size, AlbumReportOption_Enable, AlbumImageOrientation_Unknown0, &entry);
            capssuExit();
        }
    }
    std::free(buffer);
    if (R_FAILED(rc))
    {
        char text[64];
        std::snprintf(text, sizeof text, "Captura falhou (0x%x)", (unsigned)rc);
        toast(text);
    }
    else
        toast("Captura salva no Album");
}

void handleHomeButton()
{
    if (g_holderOpen)
    {
        appletHolderRequestExitOrTerminate(&g_holder, 10000000000ULL);
        return;
    }
    trace("HOME fg=%d app=%d", g_foreground, g_appOpen);
    if (!g_foreground)
        takeForeground();
    else if (g_callbacks.homePressed && g_callbacks.homePressed())
        return; // a tela de bloqueio tratou (e retoma o jogo se for o caso)
    else if (g_appOpen)
        resumeApplication(); // HOME no HOME volta para o jogo, como no original
}

void handleGeneralChannel()
{
    if (!g_generalReady || R_FAILED(eventWait(&g_generalEvent, 0)))
        return;
    AppletStorage storage;
    while (R_SUCCEEDED(appletPopFromGeneralChannel(&storage)))
    {
        GeneralHeader header = {};
        s64 size             = 0;
        if (R_SUCCEEDED(appletStorageGetSize(&storage, &size)) && size >= (s64)sizeof header
            && R_SUCCEEDED(appletStorageRead(&storage, 0, &header, sizeof header)) && header.magic == SAMS_MAGIC)
        {
            switch (header.msg)
            {
                case GeneralRequestHomeMenu:
                    handleHomeButton();
                    break;
                case GeneralSleep:
                    startSleep();
                    break;
                case GeneralShutdown:
                    appletStartShutdownSequence();
                    break;
                case GeneralReboot:
                    appletStartRebootSequence();
                    break;
                default:
                    break;
            }
        }
        appletStorageClose(&storage);
    }
}

// Retorna false quando o sistema pede para o HOME fechar.
bool handleMessage(u32 msg)
{
    if (msg != MsgCaptureShort && msg != MsgScreenShotTaken)
        trace("msg %u fg=%d app=%d", msg, g_foreground, g_appOpen);
    switch (msg)
    {
        case MsgChangeIntoForeground:
            g_foreground  = true;
            g_fgRequestAt = 0;
            break;
        case MsgChangeIntoBackground:
            // Ignorado: o HOME so para de desenhar quando ele mesmo cede a tela
            // (jogo ou applet aberto), para nunca congelar com a tela visivel.
            break;
        case MsgApplicationExited:
            // Pode ser o aviso atrasado do jogo anterior (closeApplication espera
            // sem ler mensagens e o "Fechar e abrir" ja abriu outro): com o jogo
            // atual vivo, ignora. Se sair de verdade, o StateChanged solta depois.
            if (g_appOpen && g_pmReady && appProcessAlive())
            {
                trace("ApplicationExited com jogo vivo: ignorado");
                g_exitRecheckUntil = armGetSystemTick() + armNsToTicks(3000000000ULL);
                break;
            }
            if (g_appOpen)
            {
                releaseApp();
                takeForeground();
                if (g_callbacks.appClosed)
                    g_callbacks.appClosed();
            }
            break;
        case MsgHomeShort:
            handleHomeButton();
            break;
        case MsgPowerShort:
        case MsgAutoPowerDown:
            startSleep();
            break;
        case MsgPowerMiddle:
        case MsgPowerLong:
            if (!g_foreground)
                takeForeground();
            if (g_callbacks.powerMenu)
                g_callbacks.powerMenu();
            break;
        case MsgFinishedSleepSequence:
        {
            // Acordou: a tela decide se mostra o bloqueio (e se volta ao jogo depois).
            // O jogo pode ter voltado a frente depois de comecar o sono (desbloqueio
            // terminando bem na hora): conta como "no jogo" para bloquear ao acordar.
            bool wasInApp = (g_sleeping && g_appWasFront) || (g_appOpen && !g_foreground);
            g_sleeping    = false;
            if (wasInApp && !g_foreground && !g_holderOpen)
            {
                g_wakePending = true; // so desenha o bloqueio com a tela confirmada
                takeForeground();
            }
            else if (g_callbacks.woke)
                g_callbacks.woke(wasInApp);
            break;
        }
        case MsgSdCardRemoved:
            if (g_callbacks.sdRemoved)
                g_callbacks.sdRemoved();
            break;
        case MsgCaptureShort:
            g_captureTick = armGetSystemTick();
            break;
        case MsgScreenShotTaken:
            g_captureTick = 0;
            break;
        default:
            break;
    }
    return appletProcessMessage(msg);
}

bool pump()
{
    u32 msg = 0;
    while (R_SUCCEEDED(appletGetMessage(&msg)))
    {
        if (!handleMessage(msg))
            return false;
    }
    handleGeneralChannel();


    // Jogo fechou sem mandar ApplicationExited (ex.: erro): solta o handle e volta.
    // O evento tambem pode acender em troca de estado (ex.: HOME suspendeu o jogo);
    // fechar o handle nessa hora mata o jogo. So solta se o processo sumiu mesmo.
    // ApplicationExited ignorado com o processo ainda listado: confere de novo
    // por alguns segundos, caso o jogo atual tenha mesmo saido.
    bool recheck = g_exitRecheckUntil && armGetSystemTick() < g_exitRecheckUntil;
    if (!recheck)
        g_exitRecheckUntil = 0;
    if (g_appOpen && (recheck || appletApplicationCheckFinished(&g_app)))
    {
        if (appProcessAlive())
        {
            if (!recheck)
            {
                trace("StateChanged com jogo vivo: ignorado");
                eventClear(&g_app.StateChangedEvent);
            }
        }
        else
        {
            trace("StateChanged: jogo saiu");
            releaseApp();
            takeForeground();
            if (g_callbacks.appClosed)
                g_callbacks.appClosed();
        }
    }

    // hbmenu/Album fechado: o HOME volta para a frente sozinho.
    if (g_holderOpen && appletHolderCheckFinished(&g_holder))
    {
        appletHolderJoin(&g_holder);
        appletHolderClose(&g_holder);
        g_holderOpen = false;
        g_foreground = true;
        if (g_holderLoader)
            ecs::cancel(SH_LOADER_PROGRAM_ID); // ja e so limpeza: o ldr solta sozinho
        g_holderLoader = false;
    }

    if (g_recordReady && R_SUCCEEDED(eventWait(&g_recordEvent, 0)))
    {
        eventClear(&g_recordEvent);
        if (g_callbacks.recordsChanged)
            g_callbacks.recordsChanged();
    }
    if (g_gcFailReady && R_SUCCEEDED(eventWait(&g_gcFailEvent, 0)))
    {
        eventClear(&g_gcFailEvent);
        if (g_callbacks.gameCardFailed)
            g_callbacks.gameCardFailed(nsGetLastGameCardMountFailureResult());
    }

    // Dormir com o jogo na frente: com a tela confirmada mostra o bloqueio; se o
    // sistema nao entregar a tela logo, dorme assim mesmo (o bloqueio vem ao acordar).
    if (g_sleepPending)
    {
        if (g_foreground)
            lockThenSleep();
        else if (armTicksToNs(armGetSystemTick() - g_sleepPending) > 800000000ULL)
        {
            trace("sem frente: dorme sem bloqueio");
            g_sleepPending = 0;
            appletStartSleepSequence(true);
        }
    }
    if (g_wakePending && g_foreground)
    {
        g_wakePending = false;
        if (g_callbacks.woke)
            g_callbacks.woke(true);
    }
    if (g_fgRequestAt && !g_foreground && armTicksToNs(armGetSystemTick() - g_fgRequestAt) > 3000000000ULL)
    {
        trace("frente nao veio app=%d", g_appOpen);
        g_fgRequestAt = 0;
        // Sem jogo aberto nao ha quem segure a tela: desenha assim mesmo para o
        // HOME nunca ficar preto depois que um jogo fecha.
        if (!g_appOpen && !g_holderOpen)
            g_foreground = true;
    }

    // Bloqueio ja desenhado (~0,45 s depois do pedido): agora sim dorme.
    if (g_sleepAt && armTicksToNs(armGetSystemTick() - g_sleepAt) > 450000000ULL)
    {
        g_sleepAt = 0;
        appletStartSleepSequence(true);
    }

    // Sem resposta do sistema em 800 ms: o HOME tira a foto ele mesmo.
    if (g_captureTick && armTicksToNs(armGetSystemTick() - g_captureTick) > 800000000ULL)
    {
        g_captureTick = 0;
        if (g_foreground)
            captureScreen();
    }
    return true;
}

// Substitui o appletMainLoop do borealis. Enquanto um jogo ou applet esta na frente,
// segura o laco aqui (sem desenhar) e so confere as mensagens.
bool mainLoopHook()
{
    if (!pump())
        return false;
    bool waited = false;
    u64 waitFrom = 0;
    while (!g_foreground)
    {
        if (!waited)
            waitFrom = armGetSystemTick();
        waited = true;
        waitSingle(waiterForEvent(appletGetMessageEvent()), 50000000ULL);
        if (!pump())
            return false;
    }
    // Diagnostico: quanto tempo a interface ficou sem desenhar nem ler botoes.
    if (waited)
        trace("voltou a desenhar apos %llu ms", (unsigned long long)(armTicksToNs(armGetSystemTick() - waitFrom) / 1000000ULL));
    // Voltou a desenhar: avisa antes do primeiro quadro (ex.: tirar o "Abrindo...").
    if (waited && g_callbacks.shown)
        g_callbacks.shown();
    return true;
}

} // namespace

bool isHome()
{
    return appletGetAppletType() == AppletType_SystemApplet;
}

void log(const char* fmt, ...)
{
    if (!g_home)
        return;
    char text[160];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    trace("%s", text);
}

void init(const Callbacks& callbacks)
{
    g_callbacks = callbacks;
    g_home      = isHome();
    if (!g_home)
        return;

    std::remove("sdmc:/switch/switch-home/applet.log");
    g_pmReady = R_SUCCEEDED(pmdmntInitialize());
    trace("init pm=%d", g_pmReady);

    appletSetScreenShotPermission(AppletScreenShotPermission_Enable);
    appletSetAlbumImageTakenNotificationEnabled(true);
    appletLoadAndApplyIdlePolicySettings();
    g_generalReady = R_SUCCEEDED(appletGetPopFromGeneralChannelEvent(&g_generalEvent));
    // O ns ja foi aberto pela tela (sessao da vida toda).
    g_recordReady = R_SUCCEEDED(nsGetApplicationRecordUpdateSystemEvent(&g_recordEvent));
    g_gcFailReady = hosversionAtLeast(3, 0, 0) && R_SUCCEEDED(nsGetGameCardMountFailureEvent(&g_gcFailEvent));
    brls_switch_main_loop_hook = mainLoopHook;
}

bool appRunning()
{
    return g_appOpen;
}

uint64_t runningProgramId()
{
    return g_appOpen && g_appNro.empty() ? g_appId : 0;
}

std::string runningHomebrew()
{
    return g_appOpen ? g_appNro : std::string();
}

namespace
{
void pushPreselectedUser(AppletApplication* app, const AccountUid* uid)
{
    if (uid && accountUidIsValid(uid))
    {
        SelectedUserArgument arg = {};
        arg.magic                = SELECTED_USER_MAGIC;
        arg.unk1                 = 1;
        arg.uid                  = *uid;
        AppletStorage storage;
        if (R_SUCCEEDED(appletCreateStorage(&storage, sizeof arg)))
        {
            if (R_FAILED(appletStorageWrite(&storage, 0, &arg, sizeof arg))
                || R_FAILED(appletApplicationPushLaunchParameter(app, AppletLaunchParameterKind_PreselectedUser, &storage)))
                appletStorageClose(&storage);
        }
    }
}
// Cria o save que falta antes de abrir, como o qlaunch faz. Jogos chamam
// nn::fs::MountSaveData direto e abortam se o save do usuario nao existe
// (o Cuphead fechava logo depois da logo: crash em MountSaveData).
void ensureSave(u64 appId, u64 ownerId, AccountUid uid, FsSaveDataType type, FsSaveDataSpaceId space, u64 size,
    u64 journal)
{
    if (size == 0)
        return;
    FsSaveDataAttribute attr = {};
    attr.application_id      = appId;
    attr.uid                 = uid;
    attr.save_data_type      = type;
    attr.save_data_rank      = FsSaveDataRank_Primary;

    FsFileSystem existing;
    if (R_SUCCEEDED(fsOpenSaveDataFileSystem(&existing, space, &attr)))
    {
        fsFsClose(&existing);
        return;
    }
    FsSaveDataCreationInfo info = {};
    info.save_data_size         = (s64)size;
    info.journal_size           = (s64)journal;
    info.available_size         = 0x4000; // valor fixo do qlaunch
    info.owner_id               = ownerId;
    info.save_data_space_id     = (u8)space;
    FsSaveDataMetaInfo meta     = {};
    meta.size                   = type == FsSaveDataType_Bcat ? 0 : 0x40060;
    meta.type                   = type == FsSaveDataType_Bcat ? FsSaveDataMetaType_None : FsSaveDataMetaType_Thumbnail;
    Result rc                   = fsCreateSaveDataFileSystem(&attr, &info, &meta);
    if (R_FAILED(rc))
        brls::Logger::warning("save tipo {} de {:016x}: 0x{:x}", (int)type, appId, rc);
}

void ensureSaves(u64 appId, const AccountUid* uid)
{
    auto* control = (NsApplicationControlData*)std::malloc(sizeof(NsApplicationControlData));
    if (!control)
        return;
    u64 size = 0;
    if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, appId, control, sizeof *control, &size)))
    {
        const NacpStruct& nacp = control->nacp;
        const u64 owner        = nacp.save_data_owner_id;
        if (uid && accountUidIsValid(uid))
            ensureSave(appId, owner, *uid, FsSaveDataType_Account, FsSaveDataSpaceId_User,
                nacp.user_account_save_data_size, nacp.user_account_save_data_journal_size);
        ensureSave(appId, owner, {}, FsSaveDataType_Device, FsSaveDataSpaceId_User, nacp.device_save_data_size,
            nacp.device_save_data_journal_size);
        ensureSave(appId, owner, {}, FsSaveDataType_Temporary, FsSaveDataSpaceId_Temporary,
            nacp.temporary_storage_size, 0);
        ensureSave(appId, owner, {}, FsSaveDataType_Cache, FsSaveDataSpaceId_User, nacp.cache_storage_size,
            nacp.cache_storage_journal_size);
        ensureSave(appId, 0x010000000000000C, {}, FsSaveDataType_Bcat, FsSaveDataSpaceId_User,
            nacp.bcat_delivery_cache_storage_size, 0x200000);
    }
    std::free(control);
}
} // namespace

void prepareLaunch(uint64_t programId, const AccountUid* uid)
{
    ensureSaves(programId, uid);
}

Result launchApplication(uint64_t programId, const AccountUid* uid)
{
    if (g_appOpen)
        closeApplication();

    trace("launch %016lx", programId);
    AppletApplication app = {};
    Result rc             = appletCreateApplication(&app, programId);
    if (R_FAILED(rc))
        return rc;
    pushPreselectedUser(&app, uid);

    appletUnlockForeground();
    rc = appletApplicationStart(&app);
    if (R_SUCCEEDED(rc))
        rc = appletApplicationRequestForApplicationToGetForeground(&app);
    if (R_FAILED(rc))
    {
        appletApplicationClose(&app);
        return rc;
    }

    g_app     = app;
    g_appOpen = true;
    g_appId   = programId;
    g_foreground = false; // a tela ja esta preta (cortina do HOME)
    return 0;
}

Result resumeApplication()
{
    if (!g_appOpen)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    appletUnlockForeground();
    Result rc = appletApplicationRequestForApplicationToGetForeground(&g_app);
    if (R_SUCCEEDED(rc))
        g_foreground = false;
    return rc;
}

void closeApplication()
{
    if (!g_appOpen)
        return;
    // O StateChangedEvent tambem acende em troca de estado (ex.: suspensao): so solta
    // o handle quando o processo sumiu de verdade, senao o jogo morre sem salvar.
    appletApplicationTerminateAllLibraryApplets(&g_app);
    eventClear(&g_app.StateChangedEvent);
    appletApplicationRequestExit(&g_app);

    auto waitGone = [](u64 budgetNs)
    {
        const u64 start = armGetSystemTick();
        while (true)
        {
            u64 spent = armTicksToNs(armGetSystemTick() - start);
            if (spent >= budgetNs)
                return g_pmReady && !appProcessAlive();
            u64 slice = std::min<u64>(budgetNs - spent, 500000000ULL);
            Result rc = eventWait(&g_app.StateChangedEvent, slice);
            if (R_SUCCEEDED(rc))
                eventClear(&g_app.StateChangedEvent);
            // Sem pm:dmnt, volta ao jeito antigo: o evento conta como saida.
            bool alive = g_pmReady ? appProcessAlive() : R_FAILED(rc);
            trace("close: evento=%d vivo=%d", R_SUCCEEDED(rc), alive);
            if (!alive)
                return true;
        }
    };

    if (!waitGone(15000000000ULL))
    {
        trace("close: tempo esgotado, terminate");
        appletApplicationTerminate(&g_app);
        waitGone(5000000000ULL);
    }
    releaseApp();
}

namespace
{
// Abre um applet de biblioteca sem travar a tela (o pump detecta quando fecha).
// version < 0: sem CommonArguments (MiiEdit).
Result startLibraryApplet(AppletId id, s32 version, const void* data, size_t size, const void* data2 = nullptr,
    size_t size2 = 0)
{
    if (g_holderOpen)
        return 0;

    AppletHolder holder = {};
    Result rc           = appletCreateLibraryApplet(&holder, id, LibAppletMode_AllForeground);
    if (R_FAILED(rc))
        return rc;

    if (version >= 0)
    {
        LibAppletArgs args;
        libappletArgsCreate(&args, (u32)version);
        libappletArgsSetPlayStartupSound(&args, true);
        rc = libappletArgsPush(&args, &holder);
    }
    if (R_SUCCEEDED(rc) && data && size)
        rc = libappletPushInData(&holder, data, size);
    if (R_SUCCEEDED(rc) && data2 && size2)
        rc = libappletPushInData(&holder, data2, size2);
    if (R_SUCCEEDED(rc))
        rc = appletHolderStart(&holder);
    if (R_FAILED(rc))
    {
        appletHolderClose(&holder);
        return rc;
    }

    if (!g_home)
    {
        // Como .nro nao ha laco proprio: espera o applet fechar, como o libnx faz.
        appletHolderJoin(&holder);
        appletHolderClose(&holder);
        return 0;
    }
    g_holder       = holder;
    g_holderOpen   = true;
    g_holderLoader = false;
    g_foreground   = false;
    return 0;
}
} // namespace

Result openAlbumApplet()
{
    u8 arg = AlbumLaArg_ShowAllAlbumFilesForHomeMenu;
    return startLibraryApplet(AppletId_LibraryAppletPhotoViewer, 0x10000, &arg, sizeof arg);
}

Result openMiiEdit()
{
    MiiLaAppletInput in  = {};
    in.version           = hosversionAtLeast(10, 2, 0) ? 0x4 : 0x3;
    in.mode              = MiiLaAppletMode_ShowMiiEdit;
    in.special_key_code  = MiiSpecialKeyCode_Normal;
    return startLibraryApplet(AppletId_LibraryAppletMiiEdit, -1, &in, sizeof in);
}

Result openNetConnect()
{
    const u32 type = 1; // HomeMenu (mesmo valor do uLaunch)
    return startLibraryApplet(AppletId_LibraryAppletNetConnect, 1, &type, sizeof type);
}

Result openWebPage(const std::string& url)
{
    WebCommonConfig config;
    Result rc = webPageCreate(&config, url.c_str());
    if (R_SUCCEEDED(rc))
        rc = webConfigSetWhitelist(&config, ".*");
    if (R_FAILED(rc))
        return rc;
    return startLibraryApplet(AppletId_LibraryAppletWeb, (s32)config.version, &config.arg, sizeof config.arg);
}

void bringToFront()
{
    if (g_home && !g_foreground && !g_holderOpen)
        takeForeground();
}

bool inForeground()
{
    return g_foreground;
}

Result launchHomebrew(const std::string& nroPath)
{
    if (!g_home)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (g_holderOpen)
        return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);

    ShLoaderInput input = {};
    input.magic         = SH_LOADER_MAGIC;
    if (nroPath.size() >= sizeof input.nro_path)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    std::snprintf(input.nro_path, sizeof input.nro_path, "%s", nroPath.c_str());

    // O exefs do Album passa a ser o nosso carregador (romfs:/loader) so nesta abertura.
    // Durante a troca do OTA o romfs esta desmontado: nao abre agora.
    if (updater::romfsSwapping())
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    Result rc = ecs::serve(SH_LOADER_PROGRAM_ID, "romfs:/loader/applet");
    if (R_FAILED(rc))
        return rc;

    AppletHolder holder = {};
    rc                  = appletCreateLibraryApplet(&holder, AppletId_LibraryAppletPhotoViewer, LibAppletMode_AllForeground);
    if (R_SUCCEEDED(rc))
    {
        LibAppletArgs args;
        libappletArgsCreate(&args, 0);
        rc = libappletArgsPush(&args, &holder);
        if (R_SUCCEEDED(rc))
            rc = libappletPushInData(&holder, &input, sizeof input);
        if (R_SUCCEEDED(rc))
            rc = appletHolderStart(&holder);
        if (R_FAILED(rc))
            appletHolderClose(&holder);
    }
    if (R_FAILED(rc))
    {
        ecs::cancel(SH_LOADER_PROGRAM_ID);
        return rc;
    }

    g_holder       = holder;
    g_holderOpen   = true;
    g_holderLoader = true;
    g_foreground   = false;
    return 0;
}

Result launchHomebrewAsApplication(const std::string& nroPath, uint64_t hostId, const AccountUid* uid)
{
    if (!g_home)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (!hostId)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);

    ShLoaderInput input = {};
    input.magic         = SH_LOADER_MAGIC;
    if (nroPath.size() >= sizeof input.nro_path)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    std::snprintf(input.nro_path, sizeof input.nro_path, "%s", nroPath.c_str());

    // Durante a troca do OTA o romfs esta desmontado: recusa antes de fechar o jogo.
    if (updater::romfsSwapping())
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);

    if (g_appOpen)
        closeApplication();

    // Igual uLaunch: o exefs do jogo hostId vira o nosso carregador so nesta abertura,
    // e o homebrew roda como aplicativo, com a memoria toda de um jogo.
    Result rc = ecs::serve(hostId, "romfs:/loader/application");
    if (R_FAILED(rc))
        return rc;

    AppletApplication app = {};
    rc                    = appletCreateApplication(&app, hostId);
    if (R_SUCCEEDED(rc))
    {
        pushPreselectedUser(&app, uid);
        AppletStorage storage;
        rc = appletCreateStorage(&storage, sizeof input);
        if (R_SUCCEEDED(rc))
        {
            rc = appletStorageWrite(&storage, 0, &input, sizeof input);
            if (R_SUCCEEDED(rc))
                rc = appletApplicationPushLaunchParameter(&app, AppletLaunchParameterKind_UserChannel, &storage);
            if (R_FAILED(rc))
                appletStorageClose(&storage);
        }
        if (R_SUCCEEDED(rc))
        {
            appletUnlockForeground();
            rc = appletApplicationStart(&app);
            if (R_SUCCEEDED(rc))
                rc = appletApplicationRequestForApplicationToGetForeground(&app);
        }
        if (R_FAILED(rc))
            appletApplicationClose(&app);
    }
    if (R_FAILED(rc))
    {
        ecs::cancel(hostId);
        return rc;
    }

    g_app        = app;
    g_appOpen    = true;
    g_appId      = hostId;
    g_appNro     = nroPath;
    g_foreground = false; // a tela ja esta preta (cortina do HOME)
    return 0;
}

} // namespace sysapp
