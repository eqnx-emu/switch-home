#include "sysclk.hpp"

#include <algorithm>
#include <switch.h>

namespace sysclk
{
namespace
{
constexpr uint32_t API_VERSION = 4;
Service srv;
bool ready   = false;
int users    = 0; // cada open() precisa de um close()
uint32_t api = 0;

static_assert(sizeof(Context) == 88, "layout do SysClkContext");
static_assert(sizeof(TitleProfiles) == 60, "layout do SysClkTitleProfileList");
} // namespace

bool running()
{
    SmServiceName name = smEncodeName("sys:clk");
    // Extensao do Atmosphere no sm (AtmosphereHasService, 65100): diz se o nome
    // ja esta registrado, numa IPC, sem registrar nada. Olhar so o processo
    // (pm:dmnt) nao basta: logo apos o boot o sys-clk existe mas ainda nao
    // registrou, e o smGetService ficaria esperando.
    // So no 12.0+ (sm em TIPC, como o sm_ams do Atmosphere); abaixo disso o shim
    // CMIF do sm nao repassa as extensoes e cai no fallback.
    if (hosversionAtLeast(12, 0, 0))
    {
        u8 has = 0;
        if (R_SUCCEEDED(tipcDispatchInOut(smGetServiceSessionTipc(), 65100, name, has)))
            return (has & 1) != 0;
    }
    // Fallback: registrar o nome falha com "ja registrado" (0x815) quando o
    // servico existe.
    Handle handle      = INVALID_HANDLE;
    Result rc          = smRegisterService(&handle, name, false, 1);
    if (R_SUCCEEDED(rc))
    {
        svcCloseHandle(handle);
        smUnregisterService(name);
        return false;
    }
    return rc == MAKERESULT(21, 4);
}

bool open()
{
    if (ready)
    {
        users++;
        return true;
    }
    if (!running())
        return false;
    if (R_FAILED(smGetService(&srv, "sys:clk")))
        return false;
    uint32_t version = 0;
    if (R_FAILED(serviceDispatchOut(&srv, 0, version)))
        version = 0;
    api = version;
    if (version != API_VERSION)
    {
        serviceClose(&srv);
        return false;
    }
    ready = true;
    users = 1;
    return true;
}

void close()
{
    if (!ready || --users > 0)
        return;
    serviceClose(&srv);
    ready = false;
}

uint32_t apiVersion() { return api; }

bool getContext(Context& out)
{
    return ready && R_SUCCEEDED(serviceDispatchOut(&srv, 2, out));
}

bool getProfiles(uint64_t tid, TitleProfiles& out)
{
    return ready && R_SUCCEEDED(serviceDispatchInOut(&srv, 5, tid, out));
}

bool setProfiles(uint64_t tid, const TitleProfiles& profiles)
{
    if (!ready)
        return false;
    struct
    {
        uint64_t tid;
        TitleProfiles profiles;
    } args = { tid, profiles };
    return R_SUCCEEDED(serviceDispatchIn(&srv, 6, args));
}

bool setOverride(Module module, uint32_t hz)
{
    if (!ready)
        return false;
    struct
    {
        uint32_t module;
        uint32_t hz;
    } args = { (uint32_t)module, hz };
    return R_SUCCEEDED(serviceDispatchIn(&srv, 8, args));
}

std::vector<uint32_t> freqList(Module module)
{
    std::vector<uint32_t> list;
    if (!ready)
        return list;
    const uint32_t MAX = 32;
    list.resize(MAX);
    struct
    {
        uint32_t module;
        uint32_t maxCount;
    } args         = { (uint32_t)module, MAX };
    uint32_t count = 0;
    Result rc      = serviceDispatchInOut(&srv, 11, args, count,
             .buffer_attrs = { SfBufferAttr_HipcAutoSelect | SfBufferAttr_Out },
             .buffers      = { { list.data(), MAX * sizeof(uint32_t) } }, );
    if (R_FAILED(rc))
        count = 0;
    list.resize(std::min(count, MAX));
    list.erase(std::remove(list.begin(), list.end(), 0u), list.end());
    std::sort(list.begin(), list.end());
    return list;
}
} // namespace sysclk
