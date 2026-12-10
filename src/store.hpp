#pragma once
// Loja embutida: catalogo da Homebrew App Store (fortheusers.org) e instalacao no
// mesmo formato da libget (sdmc:/switch/appstore/.get/packages/<nome>/), para o
// app hb-appstore e a HOME enxergarem as mesmas instalacoes.
//
// Tudo que usa rede ou cartao SD aqui roda fora da thread da interface.

#include <atomic>
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

namespace store
{
inline const char* CDN       = "https://switch.cdn.fortheusers.org";
inline const char* STORE_DIR = "sdmc:/switch/switch-home/store/";
inline const char* GET_DIR   = "sdmc:/switch/appstore/.get/packages/";
inline const long CACHE_AGE  = 24 * 3600; // catalogo mais novo que isso nao e baixado de novo

enum class Status
{
    Get,       // nao instalado
    Installed, // instalado, mesma versao
    Update,    // instalado, versao diferente da loja
};

struct Package
{
    std::string name; // id do pacote (pasta no CDN)
    std::string title;
    std::string author;
    std::string version;
    std::string category;
    std::string license;
    std::string description; // uma linha
    std::string details;     // texto longo (\n ja convertidos)
    std::string changelog;
    std::string md5;
    std::string sha256;
    std::string binary;  // "/switch/x/x.nro" (pode ser "none" ou vazio)
    std::string updated; // "dd/mm/aaaa" como veio
    int updatedKey      = 0; // aaaammdd, para ordenar
    uint32_t sizeKb     = 0; // zip
    uint32_t extractedKb = 0;
    uint32_t downloads  = 0;
    int screens         = 0;
    Status status       = Status::Get;
    std::string installedVersion;
};

struct Catalog
{
    std::vector<Package> packages;
    std::string error;    // preenchido se nao ha catalogo nenhum
    std::string warning;  // catalogo do cache porque a rede falhou
    std::time_t fetched = 0;
};

// Le o catalogo: baixa se o cache tiver mais de CACHE_AGE (ou force), senao usa o
// cache. Ja calcula o estado de cada pacote. Pode levar alguns segundos.
Catalog loadCatalog(bool force);

// Recalcula o estado (instalado/atualizacao) a partir de .get/packages.
void refreshStatus(std::vector<Package>& packages);

std::string iconUrl(const std::string& name);
std::string bannerUrl(const std::string& name);
std::string screenUrl(const std::string& name, int index); // 1..screens
std::string iconCachePath(const std::string& name);

// Garante os icones no cache (baixa os que faltam numa unica sessao de rede): pede o
// proximo nome a next() ate ela devolver false (a fila pode crescer enquanto roda).
// done(name, ok) roda na thread que chamou; ok = o arquivo do icone esta no cache.
void fetchIcons(const std::function<bool(std::string&)>& next, const std::atomic<bool>* cancel,
    const std::function<void(const std::string&, bool)>& done);

// Baixa uma imagem para a memoria (banner, captura). Retorna "" ou o erro.
std::string fetchImage(const std::string& url, std::string& bytes);

// ---- Instalacao

struct Plan
{
    std::string error;
    std::string zip;                  // zip baixado e conferido
    std::vector<std::string> manifest; // linhas "X: caminho" (do zip ou geradas)
    bool fromZip = false;              // manifest.install veio no zip
    std::string infoJson;              // info.json do zip (vazio: gera)
    std::vector<std::string> places;   // pastas que o pacote grava ("/switch/app", "/config/app")
    bool outsideSwitch = false;        // grava fora de /switch (pede confirmacao)
    bool sysmodule = false;            // mexe em atmosphere/contents (vale apos reiniciar)
    std::vector<std::string> existing; // pacote novo para a loja, mas com arquivos ja no cartao (instalado por fora)
};

// Baixa o zip, confere md5/sha256 e monta o plano (nao grava nada fora da pasta da loja).
Plan prepare(const Package& package, const std::function<void(int)>& progress, const std::atomic<bool>* cancel);

// Extrai o plano no cartao e registra o pacote no formato da libget. Apaga o zip.
std::string apply(const Package& package, const Plan& plan, const std::function<void(int)>& progress);

// Desiste de um plano preparado (apaga o zip).
void discard(const Plan& plan);

// Remove os arquivos do pacote como a libget (arquivos "E" ficam).
std::string remove(const std::string& name);

// ---- Resumo para a HOME (sem abrir o catalogo inteiro)

struct Installed
{
    std::string nroPath; // "sdmc:/switch/x/x.nro" (vazio se o pacote nao tem .nro)
    std::string name;
    std::string version;      // instalado
    std::string storeVersion; // na loja
    bool update = false;      // a loja tem versao nova
};

struct Summary
{
    bool ok       = false;
    int catalog   = 0; // pacotes no catalogo
    int updates   = 0;
    int installed = 0;
    std::time_t time = 0;
    std::vector<Installed> packages;
};

Summary readSummary();
void writeSummary(const std::vector<Package>& packages);

// Chamado pela HOME em segundo plano: atualiza o catalogo se estiver velho (network
// true) e regrava o resumo. Retorna true se o resumo mudou ou o catalogo foi baixado de novo.
bool backgroundRefresh(bool network);
} // namespace store
