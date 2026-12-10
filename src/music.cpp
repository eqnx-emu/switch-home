// Musica de fundo: leitor de WAV em uma thread, saida pelo audout.

#include "music.hpp"
#include "i18n.hpp"
#include "system_applet.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <switch.h>

namespace music
{
namespace
{
const size_t FRAMES      = 4096;                // por buffer (~85 ms a 48 kHz)
const size_t BUFFER_SIZE = FRAMES * 2 * 2;      // estereo, 16 bits
const size_t ALIGNED     = (BUFFER_SIZE + 0xFFF) & ~0xFFF;

Thread g_thread;
bool g_threadOpen = false;
std::atomic<bool> g_quit { false };
std::atomic<bool> g_broken { false }; // so a thread da musica escreve depois do start
UEvent g_wake;                        // acorda a thread parada (HOME voltou ou stop)
FILE* g_file      = nullptr;
long g_dataStart  = 0;
long g_dataEnd    = 0;
int g_channels    = 2;

AudioOutBuffer g_buffers[2] = {};
void* g_memory[2]           = {};

uint32_t readU32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t readU16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

// Le o cabecalho e posiciona no inicio do audio. Devolve erro em texto.
std::string openWav(const std::string& path)
{
    g_file = std::fopen(path.c_str(), "rb");
    if (!g_file)
        return tr("Arquivo de musica nao encontrado");
    unsigned char header[12];
    if (std::fread(header, 1, 12, g_file) != 12 || std::memcmp(header, "RIFF", 4) || std::memcmp(header + 8, "WAVE", 4))
        return tr("A musica precisa ser .wav");

    bool fmtOk = false;
    unsigned char chunk[8];
    while (std::fread(chunk, 1, 8, g_file) == 8)
    {
        uint32_t size = readU32(chunk + 4);
        if (!std::memcmp(chunk, "fmt ", 4))
        {
            unsigned char fmt[16];
            if (size < 16 || std::fread(fmt, 1, 16, g_file) != 16)
                break;
            uint16_t format = readU16(fmt);
            g_channels      = readU16(fmt + 2);
            uint32_t rate   = readU32(fmt + 4);
            uint16_t bits   = readU16(fmt + 14);
            if (format != 1 || bits != 16 || rate != 48000 || (g_channels != 1 && g_channels != 2))
                return tr("Use WAV PCM 16 bits, 48000 Hz");
            fmtOk = true;
            std::fseek(g_file, (long)(size - 16 + (size & 1)), SEEK_CUR);
        }
        else if (!std::memcmp(chunk, "data", 4))
        {
            if (!fmtOk)
                break;
            g_dataStart = std::ftell(g_file);
            g_dataEnd   = g_dataStart + (long)size;
            // Arquivo cortado: o cabecalho promete mais do que existe.
            if (std::fseek(g_file, 0, SEEK_END) == 0)
            {
                long fileEnd = std::ftell(g_file);
                if (fileEnd > 0 && fileEnd < g_dataEnd)
                    g_dataEnd = fileEnd;
            }
            if (g_dataStart < 0 || g_dataEnd - g_dataStart < (long)g_channels * 2 ||
                std::fseek(g_file, g_dataStart, SEEK_SET) != 0)
                break;
            return "";
        }
        else
            std::fseek(g_file, (long)(size + (size & 1)), SEEK_CUR);
    }
    return tr("Arquivo WAV invalido");
}

// Enche um buffer com o proximo trecho (volta ao inicio no fim do arquivo).
// Arquivo que nao rende mais dados (SD removido, erro de leitura) marca
// g_broken e completa com silencio: nunca fica girando sem progresso.
void fill(AudioOutBuffer& buffer)
{
    int16_t* out     = (int16_t*)buffer.buffer;
    size_t frameSize = (size_t)g_channels * 2;
    size_t done      = 0;
    int stalls       = 0;
    static int16_t mono[FRAMES];
    while (done < FRAMES)
    {
        if (g_broken || g_quit)
        {
            std::memset(out + done * 2, 0, (FRAMES - done) * 4);
            break;
        }
        long pos = std::ftell(g_file);
        if (pos < g_dataStart || pos >= g_dataEnd)
        {
            if (std::fseek(g_file, g_dataStart, SEEK_SET) != 0)
            {
                g_broken = true;
                continue;
            }
            pos = g_dataStart;
        }
        size_t want = std::min(FRAMES - done, (size_t)(g_dataEnd - pos) / frameSize);
        size_t got  = 0;
        if (want > 0)
        {
            if (g_channels == 2)
                got = std::fread(out + done * 2, frameSize, want, g_file);
            else
            {
                got = std::fread(mono, 2, want, g_file);
                for (size_t i = 0; i < got; i++)
                    out[(done + i) * 2] = out[(done + i) * 2 + 1] = mono[i];
            }
        }
        if (got == 0)
        {
            // Volta ao inicio; duas voltas seguidas sem ler nada: desiste.
            std::clearerr(g_file);
            std::fseek(g_file, g_dataStart, SEEK_SET);
            if (++stalls >= 2)
                g_broken = true;
            continue;
        }
        stalls = 0;
        done += got;
    }
    buffer.data_size   = BUFFER_SIZE;
    buffer.data_offset = 0;
}

void threadMain(void*)
{
    bool running = false;
    bool queued  = false;
    while (!g_quit)
    {
        bool front = sysapp::inForeground();
        if (!front || g_broken)
        {
            if (running)
            {
                audoutStopAudioOut();
                running = false;
            }
            // Jogo na frente: dorme ate o HOME voltar (wake) em vez de acordar 10x/s.
            // O limite de 1 s cobre uma volta que nao chamou wake.
            waitSingle(waiterForUEvent(&g_wake), 1'000'000'000ULL);
            continue;
        }
        if (!running)
        {
            audoutStartAudioOut();
            running = true;
        }
        if (!queued)
        {
            for (auto& buffer : g_buffers)
            {
                fill(buffer);
                audoutAppendAudioOutBuffer(&buffer);
            }
            queued = true;
        }
        AudioOutBuffer* released = nullptr;
        u32 count                = 0;
        if (R_SUCCEEDED(audoutWaitPlayFinish(&released, &count, 100'000'000)) && released && count)
        {
            fill(*released);
            audoutAppendAudioOutBuffer(released);
        }
    }
    if (running)
        audoutStopAudioOut();
}
} // namespace

std::string start(const std::string& path)
{
    stop();
    std::string error = openWav(path);
    if (!error.empty())
    {
        if (g_file)
            std::fclose(g_file);
        g_file = nullptr;
        return error;
    }
    if (R_FAILED(audoutInitialize()))
    {
        std::fclose(g_file);
        g_file = nullptr;
        return tr("Saida de audio indisponivel");
    }
    audoutSetAudioOutVolume(0.5f);
    for (int i = 0; i < 2; i++)
    {
        g_memory[i] = memalign(0x1000, ALIGNED);
        if (!g_memory[i])
        {
            audoutExit();
            stop();
            return tr("Sem memoria para a musica");
        }
        std::memset(g_memory[i], 0, ALIGNED);
        g_buffers[i]             = {};
        g_buffers[i].buffer      = g_memory[i];
        g_buffers[i].buffer_size = ALIGNED;
    }
    g_quit   = false;
    g_broken = false;
    ueventCreate(&g_wake, true);
    if (R_FAILED(threadCreate(&g_thread, threadMain, nullptr, nullptr, 0x8000, 0x2C, -2)))
    {
        audoutExit();
        stop();
        return tr("Nao foi possivel iniciar a musica");
    }
    if (R_FAILED(threadStart(&g_thread)))
    {
        threadClose(&g_thread);
        audoutExit();
        stop();
        return tr("Nao foi possivel iniciar a musica");
    }
    g_threadOpen = true;
    return "";
}

void stop()
{
    if (g_threadOpen)
    {
        g_quit = true;
        ueventSignal(&g_wake);
        threadWaitForExit(&g_thread);
        threadClose(&g_thread);
        g_threadOpen = false;
        audoutExit();
    }
    for (auto*& memory : g_memory)
    {
        std::free(memory);
        memory = nullptr;
    }
    if (g_file)
        std::fclose(g_file);
    g_file = nullptr;
}

void wake()
{
    if (g_threadOpen)
        ueventSignal(&g_wake);
}

bool playing()
{
    // Arquivo quebrado (SD removido, erro de leitura): a thread esta parada em silencio.
    // Responder "nao" deixa o HOME reabrir a musica na proxima vez.
    return g_threadOpen && !g_broken;
}

} // namespace music
