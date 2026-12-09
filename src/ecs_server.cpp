// Servidor minimo de IFileSystem/IFile (CMIF sem dominio) para o codigo externo
// do loader do Atmosphere. O ldr so usa: OpenFile(8) no sistema de arquivos e
// Read(0) / GetSize(4) nos arquivos, alem do QueryPointerBufferSize do libnx.

#include "ecs_server.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace ecs
{
namespace
{

constexpr int MaxSessions        = 8;
constexpr u64 IdleTimeoutNs      = 60ULL * 1000000000ULL; // sem uso: desiste
constexpr u16 PointerBufferSize  = 0x400;
constexpr u32 ModuleFs           = 2;
const Result ResultPathNotFound  = MAKERESULT(ModuleFs, 1);
const Result ResultNotImplement  = MAKERESULT(ModuleFs, 3001);
const Result ResultInvalidInput  = MAKERESULT(ModuleFs, 6001);

struct Session
{
    Handle handle;
    FILE* file; // nullptr = sessao do sistema de arquivos
};

Session g_sessions[MaxSessions];
int g_count = 0;
char g_dir[128];
alignas(16) char g_pathBuffer[PointerBufferSize];

Thread g_thread;
bool g_threadOpen = false;
std::atomic<bool> g_stop { false };

Result ldrShellRegisterExternalCode(u64 programId, Handle* out)
{
    return serviceDispatchIn(ldrShellGetServiceSession(), 65000, programId,
        .out_handle_attrs = { SfOutHandleAttr_HipcMove },
        .out_handles      = out, );
}

Result ldrShellUnregisterExternalCode(u64 programId)
{
    return serviceDispatchIn(ldrShellGetServiceSession(), 65001, programId);
}

void closeSession(int idx)
{
    if (g_sessions[idx].file)
        std::fclose(g_sessions[idx].file);
    svcCloseHandle(g_sessions[idx].handle);
    g_sessions[idx] = g_sessions[--g_count];
}

void closeAll()
{
    while (g_count > 0)
        closeSession(g_count - 1);
}

// Prepara a TLS para receber: um buffer para o caminho (descritor X do cliente).
void prepareReceive()
{
    HipcRequest req = hipcMakeRequestInline(armGetTls(), .type = CmifCommandType_Invalid, .num_recv_statics = 1, );
    req.recv_list[0] = hipcMakeRecvStatic(g_pathBuffer, sizeof g_pathBuffer);
}

void writeReply(Result rc, const void* out = nullptr, size_t outSize = 0, Handle move = INVALID_HANDLE)
{
    void* base       = armGetTls();
    const u32 words  = (u32)((16 + sizeof(CmifOutHeader) + outSize + 3) / 4);
    HipcRequest hipc = hipcMakeRequestInline(base,
        .type             = CmifCommandType_Invalid,
        .num_data_words   = words,
        .num_move_handles = move != INVALID_HANDLE ? 1u : 0u, );
    if (move != INVALID_HANDLE)
        hipc.move_handles[0] = move;
    auto* header = (CmifOutHeader*)cmifGetAlignedDataStart(hipc.data_words, base);
    *header      = CmifOutHeader { CMIF_OUT_HEADER_MAGIC, 0, rc, 0 };
    if (outSize)
        std::memcpy(header + 1, out, outSize);
}

// Caminho pedido pelo ldr (ex.: "/main.npdm") dentro da pasta servida.
bool resolvePath(const HipcParsedRequest& req, char* out, size_t size)
{
    if (req.meta.num_send_statics < 1)
        return false;
    const char* path = (const char*)hipcGetStaticAddress(&req.data.send_statics[0]);
    size_t len       = hipcGetStaticSize(&req.data.send_statics[0]);
    if (!path || len == 0)
        return false;
    len = strnlen(path, len);
    if (len == 0 || path[0] != '/' || strstr(path, ".."))
        return false;
    return std::snprintf(out, size, "%s%.*s", g_dir, (int)len, path) < (int)size;
}

void handleFileSystem(const HipcParsedRequest& req, u32 cmd)
{
    char full[640];
    switch (cmd)
    {
        case 7: // GetEntryType
        {
            if (!resolvePath(req, full, sizeof full))
                return writeReply(ResultInvalidInput);
            FILE* file = std::fopen(full, "rb");
            if (!file)
                return writeReply(ResultPathNotFound);
            std::fclose(file);
            const u32 type = 1; // arquivo
            return writeReply(0, &type, sizeof type);
        }
        case 8: // OpenFile
        {
            if (!resolvePath(req, full, sizeof full))
                return writeReply(ResultInvalidInput);
            if (g_count >= MaxSessions)
                return writeReply(MAKERESULT(ModuleFs, 3201));
            FILE* file = std::fopen(full, "rb");
            if (!file)
                return writeReply(ResultPathNotFound);
            Handle server = INVALID_HANDLE, client = INVALID_HANDLE;
            Result rc     = svcCreateSession(&server, &client, 0, 0);
            if (R_FAILED(rc))
            {
                std::fclose(file);
                return writeReply(rc);
            }
            g_sessions[g_count++] = Session { server, file };
            return writeReply(0, nullptr, 0, client);
        }
        default:
            return writeReply(ResultNotImplement);
    }
}

void handleFile(FILE* file, const HipcParsedRequest& req, const u8* payload, u32 cmd)
{
    switch (cmd)
    {
        case 0: // Read(u32 option, u32 pad, s64 offset, u64 size) + buffer B
        {
            struct
            {
                u32 option;
                u32 pad;
                s64 offset;
                u64 size;
            } in;
            std::memcpy(&in, payload, sizeof in);
            if (req.meta.num_recv_buffers < 1 || in.offset < 0)
                return writeReply(ResultInvalidInput);
            void* buffer = hipcGetBufferAddress(&req.data.recv_buffers[0]);
            size_t room  = hipcGetBufferSize(&req.data.recv_buffers[0]);
            size_t want  = in.size < room ? (size_t)in.size : room;
            u64 done     = 0;
            if (want && std::fseek(file, (long)in.offset, SEEK_SET) == 0)
                done = std::fread(buffer, 1, want, file);
            return writeReply(0, &done, sizeof done);
        }
        case 4: // GetSize
        {
            s64 size = 0;
            if (std::fseek(file, 0, SEEK_END) == 0)
                size = std::ftell(file);
            return writeReply(0, &size, sizeof size);
        }
        default:
            return writeReply(ResultNotImplement);
    }
}

// Trata a mensagem na TLS. false = a sessao pediu para fechar.
bool handleRequest(int idx)
{
    void* base             = armGetTls();
    HipcParsedRequest req  = hipcParseRequest(base);
    const u32 type         = req.meta.type;
    if (type == CmifCommandType_Close)
        return false;

    auto* in = (const CmifInHeader*)cmifGetAlignedDataStart(req.data.data_words, base);
    if (type == CmifCommandType_Control || type == CmifCommandType_ControlWithContext)
    {
        if (in->command_id == 3) // QueryPointerBufferSize
        {
            const u16 size = PointerBufferSize;
            writeReply(0, &size, sizeof size);
        }
        else
            writeReply(ResultNotImplement);
        return true;
    }
    if ((type != CmifCommandType_Request && type != CmifCommandType_RequestWithContext) || in->magic != CMIF_IN_HEADER_MAGIC)
    {
        writeReply(ResultInvalidInput);
        return true;
    }

    const u8* payload = (const u8*)(in + 1);
    if (g_sessions[idx].file)
        handleFile(g_sessions[idx].file, req, payload, in->command_id);
    else
        handleFileSystem(req, in->command_id);
    return true;
}

void serverThread(void*)
{
    u64 lastActivity = armGetSystemTick();
    while (g_count > 0 && !g_stop.load())
    {
        Handle handles[MaxSessions];
        for (int i = 0; i < g_count; i++)
            handles[i] = g_sessions[i].handle;

        prepareReceive();
        s32 idx   = -1;
        Result rc = svcReplyAndReceive(&idx, handles, g_count, INVALID_HANDLE, 500000000ULL);
        if (R_VALUE(rc) == KERNELRESULT(TimedOut))
        {
            if (armTicksToNs(armGetSystemTick() - lastActivity) > IdleTimeoutNs)
                break;
            continue;
        }
        if (idx < 0 || idx >= g_count)
        {
            if (R_FAILED(rc))
                break;
            continue;
        }
        if (R_FAILED(rc)) // cliente fechou a sessao
        {
            closeSession(idx);
            continue;
        }

        lastActivity = armGetSystemTick();
        if (!handleRequest(idx))
        {
            closeSession(idx);
            continue;
        }
        s32 dummy;
        svcReplyAndReceive(&dummy, nullptr, 0, g_sessions[idx].handle, 0); // so responde
    }
    closeAll();
}

void joinThread()
{
    if (!g_threadOpen)
        return;
    g_stop.store(true);
    threadWaitForExit(&g_thread);
    threadClose(&g_thread);
    g_threadOpen = false;
    g_stop.store(false);
}

} // namespace

Result serve(u64 programId, const char* dir)
{
    joinThread();

    Result rc = ldrShellInitialize();
    if (R_FAILED(rc))
        return rc;
    ldrShellUnregisterExternalCode(programId); // registro antigo que sobrou, se houver
    Handle server = INVALID_HANDLE;
    rc            = ldrShellRegisterExternalCode(programId, &server);
    ldrShellExit();
    if (R_FAILED(rc))
        return rc;

    std::snprintf(g_dir, sizeof g_dir, "%s", dir);
    g_count       = 0;
    g_sessions[0] = Session { server, nullptr };
    g_count       = 1;

    rc = threadCreate(&g_thread, serverThread, nullptr, nullptr, 0x8000, 0x2C, -2);
    if (R_SUCCEEDED(rc))
    {
        rc = threadStart(&g_thread);
        if (R_FAILED(rc))
            threadClose(&g_thread);
    }
    if (R_FAILED(rc))
    {
        closeAll();
        cancel(programId);
        return rc;
    }
    g_threadOpen = true;
    return 0;
}

void cancel(u64 programId)
{
    if (R_SUCCEEDED(ldrShellInitialize()))
    {
        ldrShellUnregisterExternalCode(programId);
        ldrShellExit();
    }
    joinThread();
}

} // namespace ecs
