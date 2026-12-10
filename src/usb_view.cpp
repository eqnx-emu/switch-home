#include "usb_view.hpp"
#include "i18n.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <switch.h>

namespace usbview
{
namespace
{
const uint32_t WIDTH  = 1280;
const uint32_t HEIGHT = 720;
const size_t FRAME    = WIDTH * HEIGHT * 4;
const size_t CHUNK    = 0x80000; // 512 KB por envio, alinhado a pagina

Thread g_thread;
bool g_open = false;
std::atomic<bool> g_quit { false };
UEvent g_stop; // acorda a thread na hora quando o HOME manda parar

bool cableReady()
{
    UsbState state = UsbState_Detached;
    return R_SUCCEEDED(usbDsGetState(&state)) && state == UsbState_Configured;
}

// Espera uma transferencia assincrona sem prazo infinito: desiste se o HOME
// mandar parar ou o cabo sair. A pendencia e cancelada no usbCommsExit.
bool waitTransfer(Event* done)
{
    while (!g_quit)
    {
        if (R_SUCCEEDED(eventWait(done, 200'000'000)))
            return true;
        if (!cableReady())
            return false;
    }
    return false;
}

// Envio assincrono em blocos (o usbCommsWrite sincrono espera o USB para sempre).
bool sendAll(void* buffer, size_t size)
{
    Event* done = usbCommsGetWriteCompletionEvent(0);
    u8* data    = (u8*)buffer;
    size_t sent = 0;
    while (sent < size)
    {
        size_t part = size - sent < CHUNK ? size - sent : CHUNK;
        u32 urb = 0, transferred = 0;
        if (R_FAILED(usbCommsWriteAsync(data + sent, part, &urb, 0)) || !waitTransfer(done)
            || R_FAILED(usbCommsGetWriteResult(urb, &transferred, 0)) || transferred != part)
            return false;
        sent += part;
    }
    return true;
}

void threadMain(void*)
{
    void* frame   = memalign(0x1000, FRAME);
    void* request = memalign(0x1000, 0x1000);
    void* header  = memalign(0x1000, 0x1000);
    bool capsReady = frame && request && header && R_SUCCEEDED(capsscInitialize());
    Event* readDone = usbCommsGetReadCompletionEvent(0);
    bool usbOpen    = true; // usbCommsInitialize feito pelo start()

    while (frame && request && header && !g_quit)
    {
        // Pedido assincrono: da para checar g_quit sem PC conectado.
        u32 urb = 0;
        if (R_FAILED(usbCommsReadAsync(request, 4, &urb, 0)))
        {
            svcSleepThread(500'000'000);
            continue;
        }
        bool got     = false;
        bool unplug  = false;
        bool wasConn = cableReady();
        // Espera o pedido do PC, uma mudanca no cabo ou o stop, em vez de acordar e
        // perguntar o estado do USB 5 vezes por segundo o jogo inteiro.
        Event* stateEvent = usbDsGetStateChangeEvent();
        while (!g_quit)
        {
            s32 index = -1;
            Result rc = stateEvent
                ? waitMulti(&index, 2'000'000'000ULL, waiterForEvent(readDone), waiterForUEvent(&g_stop),
                      waiterForEvent(stateEvent))
                : waitMulti(&index, 200'000'000ULL, waiterForEvent(readDone), waiterForUEvent(&g_stop));
            if (R_SUCCEEDED(rc) && index == 0)
            {
                got = true;
                break;
            }
            if (g_quit)
                break;
            if (R_SUCCEEDED(rc) && index == 2 && stateEvent)
                eventClear(stateEvent);
            // Cabo saiu com a leitura pendente: essa leitura nunca termina, nem depois
            // de religar. Recomeca o USB (como na falha de envio) para o PC voltar a ver.
            bool connected = cableReady();
            if (wasConn && !connected)
            {
                unplug = true;
                break;
            }
            wasConn = connected;
        }
        if (unplug)
        {
            usbCommsExit();
            while (!g_quit && R_FAILED(usbCommsInitialize()))
                svcSleepThread(500'000'000);
            if (g_quit)
            {
                usbOpen = false;
                break;
            }
            readDone = usbCommsGetReadCompletionEvent(0);
            continue;
        }
        if (!got)
            break; // a leitura pendente e cancelada pelo usbCommsExit abaixo

        u32 size = 0;
        if (R_FAILED(usbCommsGetReadResult(urb, &size, 0)) || size != 4 || std::memcmp(request, "SHRQ", 4))
            continue;

        uint32_t length = 0;
        if (capsReady
            && R_SUCCEEDED(capsscCaptureRawImageWithTimeout(frame, FRAME, ViLayerStack_Default, WIDTH, HEIGHT, 1, 0,
                100'000'000)))
            length = (uint32_t)FRAME;

        uint32_t fields[4] = { 0, WIDTH, HEIGHT, length };
        std::memcpy(&fields[0], "SHV1", 4);
        std::memcpy(header, fields, sizeof fields);
        if (!sendAll(header, sizeof fields) || (length && !sendAll(frame, length)))
        {
            // Cabo saiu no meio: recomeca o USB do zero para nao herdar uma
            // escrita pendente nem um evento antigo.
            usbCommsExit();
            while (!g_quit && R_FAILED(usbCommsInitialize()))
                svcSleepThread(500'000'000);
            if (g_quit)
            {
                usbOpen = false;
                break;
            }
            readDone = usbCommsGetReadCompletionEvent(0);
        }
    }

    if (capsReady)
        capsscExit();
    // Cancela leituras/escritas pendentes antes de liberar os buffers delas.
    if (usbOpen)
        usbCommsExit();
    std::free(frame);
    std::free(request);
    std::free(header);
}
} // namespace

// Fecha a thread se ela ja terminou (ela mesma fecha o USB).
bool reap(u64 timeoutNs)
{
    if (R_FAILED(waitSingleHandle(g_thread.handle, timeoutNs)))
        return false;
    threadClose(&g_thread);
    g_open = false;
    return true;
}

std::string start()
{
    if (g_open && !g_quit)
        return "";
    if (g_open && !reap(200'000'000))
        return tr("Tela no PC ainda fechando, tente de novo");
    if (R_FAILED(usbCommsInitialize()))
        return tr("USB ocupado (feche DBI/Goldleaf e tente de novo)");
    g_quit = false;
    ueventCreate(&g_stop, false); // fica aceso depois do stop: toda espera seguinte sai
    // Core 1, fora do core da interface (o npdm do HOME so libera 0-2, sem core 3).
    // A prioridade 0x2D, abaixo da main dos jogos, e o que protege o jogo.
    if (R_FAILED(threadCreate(&g_thread, threadMain, nullptr, nullptr, 0x8000, 0x2D, 1))
        && R_FAILED(threadCreate(&g_thread, threadMain, nullptr, nullptr, 0x8000, 0x2D, -2)))
    {
        usbCommsExit();
        return tr("Nao foi possivel iniciar a tela no PC");
    }
    g_open = true;
    threadStart(&g_thread);
    return "";
}

void stop()
{
    if (!g_open)
        return;
    if (g_quit)
    {
        reap(0); // ja pedimos para parar antes: nao trava a interface de novo
        return;
    }
    g_quit = true;
    ueventSignal(&g_stop);
    // A espera do pedido sai na hora (g_stop); as outras checam g_quit a cada 200 ms.
    reap(1'000'000'000);
}

bool running()
{
    return g_open;
}

} // namespace usbview
