// Home do Switch Home: lista real de jogos (ns), homebrews (.nro) e abas.

#include "home_activity.hpp"
#include "config.hpp"
#include "greeny.hpp"
#include "i18n.hpp"
#include "lock_activity.hpp"
#include "music.hpp"
#include "background_activity.hpp"
#include "performance_activity.hpp"
#include "pin.hpp"
#include "profile.hpp"
#include "remote.hpp"
#include "settings_activity.hpp"
#include "shortcuts.hpp"
#include "stats_activity.hpp"
#include "store.hpp"
#include "store_activity.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "usb_view.hpp"
#include "whats_new.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <malloc.h>
#include <functional>
#include <memory>
#include <tuple>
#include <borealis/extern/nanovg/stb_image.h> // so declaracoes (a implementacao vem do nanovg.c)
#include <sys/stat.h>
#include <switch.h>
#include <switch/applets/hid_la.h>
#include <switch/applets/psel.h>
#include <qrcodegen.h>

using namespace ui;

namespace
{

// Texto de "atualizacao na loja": verde-azulado escuro no tema claro, claro no escuro
// (o escuro some sobre o fundo quase preto).
NVGcolor storeTeal() { return CREAM.r < 0.5f ? nvgRGB(0x5c, 0xc8, 0xbb) : nvgRGB(0x23, 0x73, 0x6c); }

// Atalho fixo da fileira de homebrews (caminho de instalacao do README do Equinox).
constexpr const char* EQUINOX_PATH  = "sdmc:/switch/Equinox/Equinox.nro";
constexpr const char* EQUINOX_REPO  = "eqnx-emu/Equinox";
constexpr const char* EQUINOX_ASSET = "Equinox.nro";
// Cartao fixo da Loja: caminho falso (nao existe no cartao), so identifica a entrada.
constexpr const char* STORE_ENTRY = "store:loja";

// Homebrew aberto por um atalho: o sysapp so sabe o .nro real. Aqui fica qual
// entrada da fileira o abriu, para o proprio atalho aparecer "aberto" e retomar.
std::string g_launchEntry;  // nroPath da entrada ("shortcut:<id>"), vazio = .nro direto
std::string g_launchTarget; // .nro que essa entrada abriu

// nroPath da entrada da fileira que corresponde ao homebrew aberto ("" se nenhum).
std::string runningEntry()
{
    std::string nro = sysapp::runningHomebrew();
    if (!nro.empty() && !g_launchEntry.empty() && nro == g_launchTarget)
        return g_launchEntry;
    return nro;
}

// Capa personalizada: sdmc:/switch/switch-home/icons/<ID do jogo>.jpg|.png
// ou <nome do .nro sem extensao>.jpg|.png para homebrews.
std::string customIconPath(const HomeGame& game)
{
    std::string key;
    if (game.store)
        key = "loja"; // icons/loja.png troca o logo da Homebrew App Store
    else if (!game.shortcutId.empty())
        key = game.shortcutId; // atalho: icons/<id>.jpg (sem isso, homebrew usa o icone do .nro)
    else if (!game.nroPath.empty())
    {
        size_t slash = game.nroPath.find_last_of('/');
        key          = game.nroPath.substr(slash == std::string::npos ? 0 : slash + 1);
        size_t dot   = key.rfind('.');
        if (dot != std::string::npos)
            key.erase(dot);
    }
    else if (game.programId)
    {
        char id[17];
        std::snprintf(id, sizeof id, "%016llX", (unsigned long long)game.programId);
        key = id;
    }
    if (key.empty())
        return "";
    for (const char* ext : { ".jpg", ".png" })
    {
        std::string fallback = std::string(config::ICONS_DIR) + key + ext;
        std::string path     = theme::file(std::string("icons/") + key + ext, fallback);
        if (config::exists(path.c_str()))
            return path;
    }
    if (game.store)
        return "romfs:/img/store.png";
    return "";
}

// Le largura/altura de um JPEG ou PNG sem decodificar (para recusar imagens
// grandes demais antes de gastar a memoria do HOME).
bool imageSize(const std::string& path, int& width, int& height)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file)
        return false;
    unsigned char head[24];
    bool ok = false;
    if (std::fread(head, 1, sizeof head, file) == sizeof head)
    {
        if (!std::memcmp(head, "\x89PNG", 4))
        {
            width  = (head[16] << 24) | (head[17] << 16) | (head[18] << 8) | head[19];
            height = (head[20] << 24) | (head[21] << 16) | (head[22] << 8) | head[23];
            ok     = true;
        }
        else if (head[0] == 0xFF && head[1] == 0xD8)
        {
            std::fseek(file, 2, SEEK_SET);
            unsigned char marker[9];
            while (std::fread(marker, 1, 4, file) == 4 && marker[0] == 0xFF)
            {
                int type   = marker[1];
                int length = (marker[2] << 8) | marker[3];
                bool sof   = type >= 0xC0 && type <= 0xCF && type != 0xC4 && type != 0xC8 && type != 0xCC;
                if (sof)
                {
                    if (std::fread(marker + 4, 1, 5, file) == 5)
                    {
                        height = (marker[5] << 8) | marker[6];
                        width  = (marker[7] << 8) | marker[8];
                        ok     = true;
                    }
                    break;
                }
                if (length < 2)
                    break;
                std::fseek(file, length - 2, SEEK_CUR);
            }
        }
    }
    std::fclose(file);
    return ok;
}

bool imageFits(const std::string& path, int maxWidth, int maxHeight)
{
    int width = 0, height = 0;
    if (!imageSize(path, width, height) || width <= 0 || height <= 0 || width > maxWidth || height > maxHeight)
    {
        brls::Logger::warning("Imagem ignorada (grande demais ou invalida): {}", path);
        return false;
    }
    return true;
}

// Lado maximo de uma capa na memoria. O icone do sistema tem 256 px; o cartao em foco
// tem 204 px logicos, que no modo TV (1080p) viram ~306 px de tela: reduzir para 204
// borraria a capa na TV. So imagens maiores (capas personalizadas) encolhem.
constexpr int ICON_MAX_SIDE = 256;

// Decodifica o icone uma unica vez e libera o JPEG.
int textureFor(HomeGame& game)
{
    if (!game.texture && !game.customChecked)
    {
        game.customChecked = true;
        std::string custom = customIconPath(game);
        if (!custom.empty() && imageFits(custom, 512, 512))
        {
            game.texture = nvgCreateImage(brls::Application::getNVGContext(), custom.c_str(), 0);
            if (game.texture)
            {
                std::vector<unsigned char>().swap(game.icon);
                return game.texture;
            }
        }
    }
    if (!game.texture && !game.icon.empty())
    {
        game.texture = nvgCreateImageMem(brls::Application::getNVGContext(), 0, game.icon.data(), (int)game.icon.size());
        std::vector<unsigned char>().swap(game.icon);
    }
    return game.texture;
}

// Ajustes > Tamanho dos cartoes ("compact" mostra mais jogos na tela).
float COVER_SMALL = 168.0f;
float COVER_BIG   = 204.0f;

void loadCardSize()
{
    bool compact = config::get("card_size") == "compact";
    COVER_SMALL  = compact ? 132.0f : 168.0f;
    COVER_BIG    = compact ? 164.0f : 204.0f;
}

// Capa focavel: so ela recebe o seletor azul e cresce quando esta em foco.
class CoverBox : public brls::Box
{
  public:
    CoverBox(brls::Box* card, brls::Label* name)
        : brls::Box(brls::Axis::COLUMN)
        , card(card)
        , name(name)
    {
        size.reset(COVER_SMALL);
        apply();
    }

    ~CoverBox() override
    {
        for (auto& entry : lit)
            if (entry.second == this)
                entry.second = nullptr;
    }

    // Fileira principal (jogos, homebrews, pastas): as capas fora da selecao ficam a 60%
    // e sem nome; so a selecionada mostra o nome. Na grade de uma pasta aberta, todas normais.
    void setRowStyle(bool on)
    {
        rowStyle = on;
        if (on)
            setSelectedLook(false);
    }

    void onFocusGained() override
    {
        brls::Box::onFocusGained();
        animateTo(COVER_BIG);
        if (rowStyle)
            select();
    }

    // Fileira remontada sem o foco voltar para ela (foco nas abas, carga terminando):
    // acende a capa do jogo do destaque, ou a primeira, para a fileira nao ficar toda apagada.
    static void lightDefault(brls::Box* row, uint64_t programId, const std::string& nroPath)
    {
        CoverBox* first = nullptr;
        for (auto* card : row->getChildren())
        {
            auto* box = dynamic_cast<brls::Box*>(card);
            if (!box || box->getChildren().empty())
                continue;
            auto* cover = dynamic_cast<CoverBox*>(box->getChildren().front());
            if (!cover || !cover->rowStyle)
                continue;
            if (litFor(row) == cover)
                return;
            if (!first)
                first = cover;
            bool match = nroPath.empty() ? programId && cover->programId == programId : cover->nroPath == nroPath;
            if (match)
            {
                cover->select();
                return;
            }
        }
        if (first)
            first->select();
    }

    // Anel duplo do foco: faixa creme colada na capa (separa a capa de capturas e papel de
    // parede); o anel na tinta (borealis, padding 6) e desenhado depois, por fora dela.
    void frame(brls::FrameContext* ctx) override
    {
        brls::Box::frame(ctx);
        if (!isFocused() || getVisibility() != brls::Visibility::VISIBLE
            || brls::Application::getInputType() == brls::InputType::TOUCH)
            return;
        NVGcontext* vg = ctx->vg;
        brls::Rect r = getFrame(); // mesma posicao que o borealis usa para desenhar a capa
        float x = r.getMinX(), y = r.getMinY(), w = r.getWidth(), h = r.getHeight();
        nvgBeginPath(vg);
        // Raio 12,5: o mesmo da borda de dentro do anel do borealis (sem fresta nos cantos).
        nvgRoundedRect(vg, x - 6, y - 6, w + 12, h + 12, 12.5f);
        nvgRoundedRect(vg, x, y, w, h, 10);
        nvgPathWinding(vg, NVG_HOLE);
        nvgFillColor(vg, CREAM);
        nvgFill(vg);
    }

    void onFocusLost() override
    {
        brls::Box::onFocusLost();
        animateTo(COVER_SMALL);
    }

    brls::View* image = nullptr;

    // Icone decodificado depois que a capa foi montada: troca o monograma pela imagem.
    void setTexture(int texture)
    {
        if (image || !texture)
            return;
        clearViews(true); // so o monograma (a capa nao tem outros filhos)
        auto* img = new TextureView(texture, 10);
        image     = img;
        addView(img);
        apply();
        brls::Application::requestFrame(); // capa chega da thread de carga
    }

    // Abrindo este item: escurece a capa e desenha um circulo girando por cima.
    static inline CoverBox* loading = nullptr;

    // O que esta capa abre (para marcar o jogo/homebrew suspenso).
    uint64_t programId = 0;
    std::string nroPath;
    bool pinned  = false; // atalho fixo: selo "FIXO" no canto
    bool missing = false; // app nao instalado: capa apagada com "INSTALAR" ou o progresso
    bool favorite = false; // estrela dourada no canto
    const char* badge = nullptr; // atalho: selo "SITE" ou "ATALHO" no canto
    bool globe = false;          // atalho de site sem capa: desenha um globo
    bool updatable = false;      // a loja tem versao nova: selo verde-azulado "ATUALIZAR"
    int storeUpdates = 0;        // cartao da Loja: bolinha vermelha com o numero de atualizacoes

    // Progresso do download do atalho nao instalado (-1: parado).
    static inline int installPercent = -1;

    bool isRunning() const
    {
        if (programId)
            return programId == sysapp::runningProgramId();
        return !nroPath.empty() && nroPath == runningEntry();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        if (missing)
        {
            drawInstallOverlay(vg, x, y, width, height);
            return;
        }
        if (globe && !image)
            drawGlobe(vg, x, y, width, height);
        if (pinned)
            drawPinBadge(vg, x, y, "FIXO");
        else if (updatable)
            drawPinBadge(vg, x, y, "ATUALIZAR", nvgRGB(0x23, 0x73, 0x6c));
        else if (badge)
            drawPinBadge(vg, x, y, badge);
        if (storeUpdates > 0)
            drawCountBadge(vg, x, y, width);
        else if (favorite)
            drawFavoriteStar(vg, x, y, width);
        if (loading != this)
        {
            if (isRunning())
                drawRunningBadge(vg, x, y, width, height);
            return;
        }
        brls::Application::requestFrame(); // spinner anda pelo relogio: desenha todo quadro
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 10);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, 175));
        nvgFill(vg);

        float cx = x + width / 2, cy = y + height / 2, radius = std::min(width, height) * 0.16f;
        nvgStrokeWidth(vg, 5);
        nvgLineCap(vg, NVG_ROUND);
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, radius);
        nvgStrokeColor(vg, nvgRGBA(255, 255, 255, 55));
        nvgStroke(vg);
        float angle = std::fmod(seconds() * 7.5f, 6.2831853f);
        nvgBeginPath(vg);
        nvgArc(vg, cx, cy, radius, angle, angle + 1.7f, NVG_CW);
        nvgStrokeColor(vg, nvgRGB(255, 255, 255));
        nvgStroke(vg);
    }

    static float seconds() { return (float)(armTicksToNs(armGetSystemTick()) % 600000000000ull) / 1e9f; }

  private:
    static int boldFace()
    {
        int face = brls::Application::getFont(TEXT_BOLD);
        return face == brls::FONT_INVALID ? brls::Application::getFont(brls::FONT_REGULAR) : face;
    }

    // Favorito: estrela dourada num circulo escuro, no canto de cima a direita.
    void drawFavoriteStar(NVGcontext* vg, float x, float y, float width)
    {
        float alpha = getAlpha();
        float r = 14, cx = x + width - 8 - r, cy = y + 8 + r;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, (unsigned char)(140 * alpha)));
        nvgFill(vg);
        nvgBeginPath(vg);
        for (int i = 0; i < 10; i++)
        {
            float angle = -NVG_PI / 2 + (float)i * NVG_PI / 5;
            float len   = (i % 2 == 0) ? 9.5f : 4.0f;
            float px = cx + std::cos(angle) * len, py = cy + 0.5f + std::sin(angle) * len;
            if (i == 0)
                nvgMoveTo(vg, px, py);
            else
                nvgLineTo(vg, px, py);
        }
        nvgClosePath(vg);
        nvgFillColor(vg, nvgRGBA(0xE3, 0xA9, 0x2B, (unsigned char)(255 * alpha)));
        nvgFill(vg);
    }

    // Atalho de site sem capa propria: globo branco (circulo, meridianos e paralelos).
    void drawGlobe(NVGcontext* vg, float x, float y, float width, float height)
    {
        float alpha = getAlpha();
        float cx = x + width / 2, cy = y + height / 2, r = std::min(width, height) * 0.24f;
        nvgStrokeColor(vg, nvgRGBA(255, 255, 255, (unsigned char)(225 * alpha)));
        nvgStrokeWidth(vg, std::max(2.5f, width * 0.018f));
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r);
        nvgEllipse(vg, cx, cy, r * 0.45f, r);
        nvgMoveTo(vg, cx, cy - r);
        nvgLineTo(vg, cx, cy + r);
        nvgMoveTo(vg, cx - r, cy);
        nvgLineTo(vg, cx + r, cy);
        float dy = r * 0.5f, dx = r * 0.866f; // paralelos a meia altura
        nvgMoveTo(vg, cx - dx, cy - dy);
        nvgLineTo(vg, cx + dx, cy - dy);
        nvgMoveTo(vg, cx - dx, cy + dy);
        nvgLineTo(vg, cx + dx, cy + dy);
        nvgStroke(vg);
    }

    // Loja: atualizacoes disponiveis numa bolinha vermelha no canto de cima a direita.
    void drawCountBadge(NVGcontext* vg, float x, float y, float width)
    {
        float alpha = getAlpha();
        char text[8];
        std::snprintf(text, sizeof text, storeUpdates > 99 ? "99+" : "%d", storeUpdates);
        nvgFontFaceId(vg, boldFace());
        nvgFontSize(vg, 15);
        float bounds[4];
        float textWidth = nvgTextBounds(vg, 0, 0, text, nullptr, bounds);
        float h = 28, w = std::max(h, textWidth + 14), right = x + width - 8, top = y + 8;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, right - w, top, w, h, h / 2);
        nvgFillColor(vg, nvgRGBA(0xd9, 0x2b, 0x1e, (unsigned char)(255 * alpha)));
        nvgFill(vg);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, (unsigned char)(255 * alpha)));
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgText(vg, right - w / 2, top + h / 2 + 1, text, nullptr);
    }

    // Atalho fixo ("FIXO"), atalho do usuario ("SITE"/"ATALHO") ou "ATUALIZAR": pilula no canto.
    void drawPinBadge(NVGcontext* vg, float x, float y, const char* text, NVGcolor fill = nvgRGBA(0, 0, 0, 140))
    {
        float alpha = getAlpha();
        text        = tr(text); // FIXO, SITE, ATALHO, ATUALIZAR
        nvgFontFaceId(vg, boldFace());
        nvgFontSize(vg, 13);
        nvgTextLetterSpacing(vg, 1);
        float bounds[4];
        float textWidth = nvgTextBounds(vg, 0, 0, text, nullptr, bounds);
        float w = textWidth + 16, h = 20, left = x + 8, top = y + 8;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, left, top, w, h, h / 2);
        fill.a *= alpha;
        nvgFillColor(vg, fill);
        nvgFill(vg);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, (unsigned char)(255 * alpha)));
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgText(vg, left + 8, top + h / 2 + 1, text, nullptr);
        nvgTextLetterSpacing(vg, 0);
    }

    // Nao instalado: escurece a capa e mostra a seta de download com "INSTALAR", ou,
    // baixando, a porcentagem com uma barra.
    void drawInstallOverlay(NVGcontext* vg, float x, float y, float width, float height)
    {
        float alpha = getAlpha();
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 10);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, (unsigned char)(150 * alpha)));
        nvgFill(vg);

        NVGcolor white = nvgRGBA(255, 255, 255, (unsigned char)(255 * alpha));
        float cx = x + width / 2, cy = y + height / 2;
        nvgFontFaceId(vg, boldFace());
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, white);
        if (installPercent < 0)
        {
            float s = width * 0.11f; // meia largura da seta
            nvgStrokeColor(vg, white);
            nvgStrokeWidth(vg, std::max(3.0f, width * 0.022f));
            nvgLineCap(vg, NVG_ROUND);
            nvgLineJoin(vg, NVG_ROUND);
            float top = cy - s * 2.1f;
            nvgBeginPath(vg);
            nvgMoveTo(vg, cx, top);
            nvgLineTo(vg, cx, top + s * 1.9f);
            nvgMoveTo(vg, cx - s * 0.9f, top + s * 1.0f);
            nvgLineTo(vg, cx, top + s * 1.9f);
            nvgLineTo(vg, cx + s * 0.9f, top + s * 1.0f);
            nvgMoveTo(vg, cx - s * 1.2f, top + s * 2.5f);
            nvgLineTo(vg, cx + s * 1.2f, top + s * 2.5f);
            nvgStroke(vg);
            nvgFontSize(vg, width * 0.095f);
            nvgTextLetterSpacing(vg, 1.5f);
            nvgText(vg, cx, cy + s * 1.3f, tr("INSTALAR"), nullptr);
            nvgTextLetterSpacing(vg, 0);
            return;
        }
        char text[8];
        std::snprintf(text, sizeof text, "%d%%", installPercent);
        nvgFontSize(vg, width * 0.16f);
        nvgText(vg, cx, cy, text, nullptr);
        float barLeft = x + 14, barWidth = width - 28, barTop = y + height - 22;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, barLeft, barTop, barWidth, 6, 3);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, (unsigned char)(80 * alpha)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, barLeft, barTop, barWidth * installPercent / 100.0f, 6, 3);
        nvgFillColor(vg, white);
        nvgFill(vg);
    }

    // Jogo suspenso: faixa escura embaixo da capa com "> ABERTO", como a HOME original
    // marca o software em execucao.
    void drawRunningBadge(NVGcontext* vg, float x, float y, float width, float height)
    {
        float alpha = getAlpha();
        float band  = std::max(30.0f, height * 0.19f);
        float top   = y + height - band;
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, x, top, width, band, 0, 0, 10, 10);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, (unsigned char)(185 * alpha)));
        nvgFill(vg);

        float size = band * 0.36f;
        int face   = brls::Application::getFont(TEXT_BOLD);
        if (face == brls::FONT_INVALID)
            face = brls::Application::getFont(brls::FONT_REGULAR);
        nvgFontFaceId(vg, face);
        nvgFontSize(vg, band * 0.5f);
        const char* text = tr("ABERTO");
        float bounds[4];
        float textWidth = nvgTextBounds(vg, 0, 0, text, nullptr, bounds);
        float gap       = size * 0.7f;
        float left      = x + (width - (size + gap + textWidth)) / 2;
        float mid       = top + band / 2;

        NVGcolor white = nvgRGBA(255, 255, 255, (unsigned char)(255 * alpha));
        nvgBeginPath(vg);
        nvgMoveTo(vg, left, mid - size / 2);
        nvgLineTo(vg, left + size * 0.9f, mid);
        nvgLineTo(vg, left, mid + size / 2);
        nvgClosePath(vg);
        nvgFillColor(vg, white);
        nvgFill(vg);

        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, white);
        nvgText(vg, left + size + gap, mid + 1, text, nullptr);
    }

    brls::Box* card;
    brls::Label* name;
    brls::Animatable size;
    bool rowStyle = false;
    // Capa acesa de cada fileira (chave: a caixa da fileira), para que trocar de aba nao
    // deixe duas capas acesas na mesma fileira.
    static inline std::vector<std::pair<brls::View*, CoverBox*>> lit;

    static CoverBox*& litFor(brls::View* row)
    {
        for (auto& entry : lit)
            if (entry.first == row)
                return entry.second;
        lit.push_back({ row, nullptr });
        return lit.back().second;
    }

    void select()
    {
        CoverBox*& current = litFor(card->getParent());
        if (current && current != this)
            current->setSelectedLook(false);
        current = this;
        setSelectedLook(true);
    }

    void setSelectedLook(bool on)
    {
        setAlpha(on ? 1.0f : 0.6f);
        name->setVisibility(on ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    }

    void animateTo(float target)
    {
        float current = size.getValue();
        size.reset(current);
        size.addStep(target, 140, brls::EasingFunction::quadraticOut);
        size.setTickCallback([this] { apply(); });
        size.setEndCallback([this](bool) { apply(); });
        size.start();
    }

    void apply()
    {
        float value = size.getValue();
        setDimensions(value, value);
        card->setWidth(value);
        name->setWidth(value);
        if (image)
            image->setDimensions(value, value);
    }
};

// Trofeu das conquistas (desenho proprio, grade de 24): mesma forma em todos
// os niveis, so a cor muda. Bloqueada = so contorno.
class TrophyIcon : public brls::View
{
  public:
    enum Kind { Bronze, Silver, Gold, Platinum };

    TrophyIcon(float size, Kind kind, bool locked = false)
        : kind(kind)
        , locked(locked)
    {
        setDimensions(size, size);
        setShrink(0);
    }

    void setKind(Kind value, bool isLocked = false)
    {
        kind   = value;
        locked = isLocked;
    }

    static Kind fromTier(greeny::Tier tier)
    {
        return tier == greeny::Tier::Gold ? Gold : tier == greeny::Tier::Silver ? Silver : Bronze;
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        const float s = width / 24.0f;
        auto X        = [&](float v) { return x + v * s; };
        auto Y        = [&](float v) { return y + v * s; };
        NVGcolor color = locked ? nvgRGB(0xB8, 0xB0, 0x9C)
            : kind == Gold      ? nvgRGB(0xE3, 0xA9, 0x2B)
            : kind == Silver    ? nvgRGB(0xA7, 0xAD, 0xB3)
            : kind == Platinum  ? nvgRGB(0x7F, 0xB4, 0xE0)
                                : nvgRGB(0xC2, 0x7A, 0x3A);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeColor(vg, color);
        nvgFillColor(vg, color);

        // taca
        nvgBeginPath(vg);
        nvgMoveTo(vg, X(7), Y(3));
        nvgLineTo(vg, X(17), Y(3));
        nvgLineTo(vg, X(17), Y(8));
        nvgArc(vg, X(12), Y(8), 5 * s, 0, NVG_PI, NVG_CW);
        nvgClosePath(vg);
        if (locked)
        {
            nvgStrokeWidth(vg, 1.6f * s);
            nvgStroke(vg);
        }
        else
            nvgFill(vg);

        // alcas (sempre contorno)
        nvgBeginPath(vg);
        nvgMoveTo(vg, X(7), Y(5));
        nvgLineTo(vg, X(4), Y(5));
        nvgLineTo(vg, X(4), Y(6));
        nvgArc(vg, X(7), Y(6), 3 * s, NVG_PI, NVG_PI / 2, NVG_CCW);
        nvgMoveTo(vg, X(17), Y(5));
        nvgLineTo(vg, X(20), Y(5));
        nvgLineTo(vg, X(20), Y(6));
        nvgArc(vg, X(17), Y(6), 3 * s, 0, NVG_PI / 2, NVG_CW);
        nvgStrokeWidth(vg, 1.6f * s);
        nvgStroke(vg);

        // haste
        nvgBeginPath(vg);
        nvgRect(vg, X(11), Y(12.5f), 2 * s, 4 * s);
        nvgFill(vg);

        // base
        nvgBeginPath(vg);
        if (locked)
        {
            nvgRoundedRect(vg, X(8), Y(17), 8 * s, 3 * s, 1 * s);
            nvgStrokeWidth(vg, 1.4f * s);
            nvgStroke(vg);
        }
        else
        {
            nvgRoundedRect(vg, X(8), Y(17), 8 * s, 3 * s, 1 * s);
            nvgFill(vg);
        }
    }

  private:
    Kind kind;
    bool locked;
};

// Barra que corre sem parar na faixa de baixo enquanto um app abre.
class LoadingBar : public brls::View
{
  public:
    LoadingBar()
    {
        setHeight(6);
        setGrow(1);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, height / 2);
        nvgFillColor(vg, SURFACE);
        nvgFill(vg);

        brls::Application::requestFrame(); // barra anda pelo relogio: desenha todo quadro
        float segment = width * 0.22f;
        float t       = std::fmod(CoverBox::seconds() / 1.3f, 1.0f);
        float start   = x - segment + (width + segment) * t;
        float left = std::max(start, x), right = std::min(start + segment, x + width);
        if (right <= left)
            return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, left, y, right - left, height, height / 2);
        nvgFillColor(vg, INK);
        nvgFill(vg);
    }
};

// Cortina preta da tela inteira: escurece o HOME antes de passar a tela para o app,
// para o ultimo quadro do HOME (que o sistema segura) ser so preto.
class Curtain : public brls::View
{
  public:
    explicit Curtain(brls::Animatable* level) : level(level)
    {
        setPositionType(brls::PositionType::ABSOLUTE);
        setPositionTop(0);
        setPositionLeft(0);
        setDimensions(1280, 720);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float value = level->getValue();
        if (value <= 0.0f)
            return;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, (unsigned char)(std::min(value, 1.0f) * 255)));
        nvgFill(vg);
    }

  private:
    brls::Animatable* level;
};

// Le icone e NACP (nome, autor, versao) de dentro de um .nro. Atalho de homebrew:
// le o .nro de destino e guarda o nome do atalho (o app vira o "estudio").
void readNroAssets(HomeGame& game)
{
    const bool shortcut = !game.shortcutId.empty();
    FILE* file = std::fopen((shortcut ? game.target : game.nroPath).c_str(), "rb");
    if (!file)
        return;

    NroStart start;
    NroHeader header;
    NroAssetHeader assets;
    bool ok = std::fread(&start, sizeof start, 1, file) == 1 && std::fread(&header, sizeof header, 1, file) == 1
        && header.magic == NROHEADER_MAGIC && std::fseek(file, header.size, SEEK_SET) == 0
        && std::fread(&assets, sizeof assets, 1, file) == 1 && assets.magic == NROASSETHEADER_MAGIC;

    if (ok)
    {
        std::fseek(file, 0, SEEK_END);
        game.sizeBytes = (uint64_t)std::ftell(file);

        if (assets.nacp.size >= sizeof(NacpStruct))
        {
            auto* nacp = (NacpStruct*)std::malloc(sizeof(NacpStruct));
            if (nacp)
            {
                if (std::fseek(file, header.size + assets.nacp.offset, SEEK_SET) == 0
                    && std::fread(nacp, sizeof(NacpStruct), 1, file) == 1)
                {
                    NacpLanguageEntry* entry = nullptr;
                    nacpGetLanguageEntry(nacp, &entry);
                    if (entry && entry->name[0] != '\0' && shortcut)
                        game.studio = i18n::format(tr("Atalho de %s"), entry->name);
                    else if (entry && entry->name[0] != '\0')
                    {
                        game.title = entry->name;
                        if (entry->author[0] != '\0')
                            game.studio = entry->author;
                    }
                    game.version = nacp->display_version;
                }
                std::free(nacp);
            }
        }

        if (assets.icon.size > 0 && assets.icon.size < 512 * 1024
            && std::fseek(file, header.size + assets.icon.offset, SEEK_SET) == 0)
        {
            game.icon.resize(assets.icon.size);
            if (std::fread(game.icon.data(), 1, assets.icon.size, file) != assets.icon.size)
                game.icon.clear();
        }
    }
    std::fclose(file);
}

} // namespace

HomeActivity::HomeActivity()
{
    themeWanted = theme::wantDark();
    darkTheme   = theme::apply(themeWanted);
    loadCardSize();

#ifdef __SWITCH__
    if (R_SUCCEEDED(psmInitialize()))
        psmReady = true;
    // nifm:s permite ligar/desligar a comunicacao sem fio nas configuracoes.
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_System)) || R_SUCCEEDED(nifmInitialize(NifmServiceType_User)))
        nifmReady = true;
    // Sessao do ns aberta a vida toda (lista, tamanhos, espaco livre, remocao).
    nsReady = R_SUCCEEDED(nsInitialize());
#endif
}

// Captura do Album atras do destaque: a imagem fica no canto de cima a direita e se
// funde com o fundo do tema a esquerda, embaixo e em cima, para o titulo seguir legivel.
// (O selo com a data saiu; a etiqueta continua guardada no cache de capturas.)
class HeroCapture : public brls::View
{
  public:
    HeroCapture()
    {
        // Comeca abaixo da linha do cabecalho: atras do relogio a imagem atrapalhava a
        // leitura (o minimapa do jogo aparecia ao lado da hora).
        setPositionType(brls::PositionType::ABSOLUTE);
        setPositionTop(TOP);
        setPositionRight(0);
        setDimensions(720, 405);
        fade.reset(0);
    }

    void show(int texture, const std::string& label)
    {
        bool same = image == texture;
        image     = texture;
        tag       = label;
        if (!same)
        {
            fade.stop();
            fade.reset(0);
            fade.addStep(1, 320, brls::EasingFunction::quadraticOut);
            fade.start();
        }
    }

    void hide() { image = 0; }
    bool showing() const { return image != 0; }
    void setMaxEdge(float alpha) { maxEdge = alpha; }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (!image)
            return;
        float k = fade.getValue() * a(nvgRGBAf(1, 1, 1, 1)).a;
        if (k <= 0)
            return;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillPaint(vg, nvgImagePattern(vg, x, y, width, height, 0, image, k));
        nvgFill(vg);

        // Com papel de parede, o creme opaco viraria um retangulo por cima dele: as
        // bordas param no mesmo alfa do veu do papel de parede.
        float cap = maxEdge;
        auto tone = [k, cap](float alpha)
        { return nvgRGBAf(ui::CREAM.r, ui::CREAM.g, ui::CREAM.b, std::min(alpha, cap) * k); };
        auto band = [vg](float bx, float by, float bw, float bh, NVGpaint paint)
        {
            nvgBeginPath(vg);
            nvgRect(vg, bx, by, bw, bh);
            nvgFillPaint(vg, paint);
            nvgFill(vg);
        };
        // Sem antialias nas faixas: as bordas suavizadas de duas faixas vizinhas se somavam
        // e desenhavam uma linha vertical fina na emenda (x + edge).
        nvgShapeAntiAlias(vg, 0);
        float edge = std::round(width * 0.22f), fadeEnd = width * 0.72f;
        band(x, y, edge, height, nvgLinearGradient(vg, x, 0, x + edge, 0, tone(1), tone(0.92f)));
        band(x + edge, y, fadeEnd - edge, height, nvgLinearGradient(vg, x + edge, 0, x + fadeEnd, 0, tone(0.92f), tone(0)));
        band(x, y + height * 0.52f, width, height * 0.48f,
            nvgLinearGradient(vg, 0, y + height, 0, y + height * 0.52f, tone(1), tone(0)));
        // Topo vai a tone(1): a captura comeca na linha do cabecalho, sem corte duro sob o relogio.
        band(x, y, width, height * 0.4f, nvgLinearGradient(vg, 0, y, 0, y + height * 0.4f, tone(1), tone(0)));
        nvgShapeAntiAlias(vg, 1);
        // Sem selo "CAPTURA · data": competia com o relogio e o destaque.
    }

  private:
    static constexpr float TOP = 118; // linha do cabecalho
    int image     = 0;
    float maxEdge = 1;
    std::string tag;
    brls::Animatable fade;
};

HomeActivity::~HomeActivity()
{
    *alive = false;
    music::stop();
    usbview::stop();
#ifdef __SWITCH__
    if (psmReady)
        psmExit();
    if (nifmReady)
        nifmExit();
    if (nsReady)
        nsExit();
    if (verifyRunning)
    {
        if (verifyDelay)
            brls::cancelDelay(verifyDelay);
        nsProgressAsyncResultClose(&verifyAsync);
        std::free(verifyBuffer);
        nsExit();
    }
#endif
}

brls::View* HomeActivity::createContentView()
{
    // As listas de jogos (ns + pdm, um pedido por jogo) e de homebrews (cartao SD) sao
    // lidas em segundo plano no fim desta funcao: a tela ficava preta por segundos no boot.
    loadProfile();

    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setBackgroundColor(CREAM);
    root->setGrow(1);

    // Imagem de fundo opcional do cartao, com um veu da cor do tema para o texto continuar legivel.
    // Um pacote de tema com background.jpg sempre mostra o proprio fundo.
    std::string background = theme::file("background.jpg", "");
    if (background.empty() && config::getBool("background", false) && config::exists(config::BACKGROUND_PATH))
        background = config::BACKGROUND_PATH;
    bool hasWallpaper = !background.empty() && imageFits(background, 1920, 1080);
    if (hasWallpaper)
    {
        auto* image = new brls::Image();
        image->setPositionType(brls::PositionType::ABSOLUTE);
        image->setPositionTop(0);
        image->setPositionLeft(0);
        image->setDimensions(1280, 720);
        image->setScalingType(brls::ImageScalingType::FILL);
        image->setImageFromFile(background);
        root->addView(image);
        auto* veil = new brls::Box();
        veil->setPositionType(brls::PositionType::ABSOLUTE);
        veil->setPositionTop(0);
        veil->setPositionLeft(0);
        veil->setDimensions(1280, 720);
        veil->setBackgroundColor(nvgRGBAf(CREAM.r, CREAM.g, CREAM.b, 0.62f));
        root->addView(veil);
    }

    // Captura do jogo em destaque: atras do cabecalho e do destaque (desenhada antes).
    heroCapture = new HeroCapture();
    if (hasWallpaper)
        heroCapture->setMaxEdge(0.62f);
    root->addView(heroCapture);

    // ---------------------------------------------------------------- cabecalho
    auto* header = new brls::Box(brls::Axis::ROW);
    header->setPadding(24, 64, 0, 64);
    header->setAlignItems(brls::AlignItems::FLEX_START);
    header->setShrink(0);

    auto* headerLeft = new brls::Box(brls::Axis::COLUMN);
    auto* nav = new brls::Box(brls::Axis::ROW);
    nav->setMarginTop(8);
    nav->addView(makeNavItem("JOGOS", Tab::Games));
    nav->addView(makeNavItem("HOMEBREWS", Tab::Homebrews));
    nav->addView(makeNavItem("SISTEMA", Tab::System));
    headerLeft->addView(nav);

    // Filtro ligado (botao X): uma linha sob as abas diz o que esta valendo.
    loadFilters();
    filterBar = new brls::Box(brls::Axis::ROW);
    filterBar->setAlignItems(brls::AlignItems::CENTER);
    filterBar->setMarginTop(6);
    filterLabel = makeLabel("", TEXT_BOLD, 17, INK);
    filterBar->addView(filterLabel);
    filterCount = makeLabel("", TEXT_BOLD, 17, MUTED);
    filterCount->setMarginLeft(14);
    filterBar->addView(filterCount);
    filterBar->setVisibility(brls::Visibility::GONE);
    headerLeft->addView(filterBar);
    header->addView(headerLeft);
    header->addView(new brls::Padding());

    // Perfil do usuario atual + bateria.
    auto* profileBox = new brls::Box(brls::Axis::ROW);
    profileBox->setAlignItems(brls::AlignItems::CENTER);
    profileBox->setMarginRight(30);

    auto* avatarBox = new brls::Box(brls::Axis::COLUMN);
    avatarBox->setDimensions(54, 54);
    avatarBox->setCornerRadius(27);
    avatarBox->setClipsToBounds(true);
    avatarBox->setBackgroundColor(colorFor(std::hash<std::string> {}(profileName)));
    avatarBox->setAlignItems(brls::AlignItems::CENTER);
    avatarBox->setJustifyContent(brls::JustifyContent::CENTER);
    avatarMono = makeLabel(profileName.empty() ? "?" : initials(profileName), DISPLAY_BOLD, 24,
        nvgRGBA(255, 255, 255, 230));
    avatarMono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    avatarBox->addView(avatarMono);
    avatarImage = new brls::Image();
    avatarImage->setDimensions(54, 54);
    avatarImage->setScalingType(brls::ImageScalingType::FILL);
    avatarImage->setVisibility(brls::Visibility::GONE);
    avatarBox->addView(avatarImage);
    profileBox->addView(avatarBox);

    auto* profileText = new brls::Box(brls::Axis::COLUMN);
    profileText->setMarginLeft(12);
    profileLabel = makeLabel(profileName.empty() ? std::string(tr("Usuario")) : profileName, TEXT_BOLD, 22, INK);
    batteryLabel = makeLabel("", TEXT_BOLD, 17, MUTED);
    batteryLabel->setMarginTop(3);
    networkLabel = makeLabel("", TEXT_BOLD, 17, MUTED);
    networkLabel->setMarginTop(2);
    profileText->addView(profileLabel);
    profileText->addView(batteryLabel);
    profileText->addView(networkLabel);
    profileBox->addView(profileText);
    header->addView(profileBox);

    if (!avatar.empty())
    {
        avatarImage->setImageFromMem(avatar.data(), (int)avatar.size());
        avatarImage->setVisibility(brls::Visibility::VISIBLE);
        avatarMono->setVisibility(brls::Visibility::GONE);
    }

    auto* clockBox = new brls::Box(brls::Axis::COLUMN);
    clockBox->setAlignItems(brls::AlignItems::FLEX_END);
    clockLabel = makeLabel("--:--", DISPLAY_BOLD, 40, INK);
    clockLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dateLabel = makeLabel("", TEXT_BOLD, 15, MUTED);
    dateLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dateLabel->setMarginTop(6);
    clockBox->addView(clockLabel);
    clockBox->addView(dateLabel);
    header->addView(clockBox);

    root->addView(header);

    auto* rule = new brls::Box(brls::Axis::ROW);
    rule->setHeight(1);
    rule->setMarginTop(14);
    rule->setMarginLeft(64);
    rule->setMarginRight(64);
    rule->setShrink(0);
    rule->setBackgroundColor(nvgRGBAf(INK.r, INK.g, INK.b, 0.14f));
    root->addView(rule);

    // ---------------------------------------------------------------- destaque
    auto* middle = new brls::Box(brls::Axis::ROW);
    middle->setGrow(1);
    middle->setPadding(16, 64, 0, 64);
    middle->setAlignItems(brls::AlignItems::FLEX_START);
    heroSection = middle;

    auto* heroText = new brls::Box(brls::Axis::COLUMN);
    heroText->setGrow(1);
    heroText->setShrink(1);
    heroText->setMarginRight(32);

    heroEyebrow = makeLabel(tr("JOGO SELECIONADO"), TEXT_BOLD, 16, MUTED);
    heroText->addView(heroEyebrow);
    heroTitle = makeLabel("", DISPLAY, 96, INK);
    heroTitle->setLineHeight(0.85f);
    heroTitle->setMarginTop(10);
    heroText->addView(heroTitle);
    heroStudio = makeLabel("", TEXT, 24, nvgRGBAf(INK.r, INK.g, INK.b, 0.72f));
    heroStudio->setMarginTop(10);
    heroText->addView(heroStudio);
    heroInfo = new brls::Box(brls::Axis::ROW);
    heroInfo->setMarginTop(22);
    for (auto& chip : heroChips)
    {
        chip.box = new brls::Box(brls::Axis::COLUMN);
        chip.box->setMarginRight(30);
        chip.label = makeLabel("", TEXT_BOLD, 16, MUTED);
        chip.value = makeLabel("", TEXT_BOLD, 22, INK);
        chip.box->addView(chip.label);
        auto* valueRow = new brls::Box(brls::Axis::ROW);
        valueRow->setAlignItems(brls::AlignItems::CENTER);
        valueRow->setMarginTop(4);
        chip.trophy = new TrophyIcon(22, TrophyIcon::Gold);
        chip.trophy->setMarginRight(7);
        chip.trophy->setVisibility(brls::Visibility::GONE);
        valueRow->addView(chip.trophy);
        valueRow->addView(chip.value);
        chip.box->addView(valueRow);
        chip.track = new brls::Box(brls::Axis::ROW);
        chip.track->setDimensions(150, 4);
        chip.track->setCornerRadius(2);
        chip.track->setMarginTop(7);
        chip.track->setBackgroundColor(nvgRGBAf(INK.r, INK.g, INK.b, 0.14f));
        chip.fill = new brls::Box(brls::Axis::ROW);
        chip.fill->setDimensions(0, 4);
        chip.fill->setCornerRadius(2);
        chip.fill->setBackgroundColor(INK);
        chip.track->addView(chip.fill);
        chip.track->setVisibility(brls::Visibility::GONE);
        chip.box->addView(chip.track);
        chip.box->setVisibility(brls::Visibility::GONE);
        heroInfo->addView(chip.box);
    }
    heroText->addView(heroInfo);
    middle->addView(heroText);

    heroCover = new brls::Box(brls::Axis::COLUMN);
    heroCover->setDimensions(200, 200);
    heroCover->setCornerRadius(10);
    heroCover->setClipsToBounds(true);
    heroCover->setAlignItems(brls::AlignItems::CENTER);
    heroCover->setJustifyContent(brls::JustifyContent::CENTER);
    heroMono = makeLabel("", DISPLAY, 100, nvgRGBA(255, 255, 255, 230));
    heroMono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    heroCover->addView(heroMono);
    heroIcon = new TextureView(0, 10);
    heroIcon->setDimensions(200, 200);
    heroIcon->setVisibility(brls::Visibility::GONE);
    heroCover->addView(heroIcon);
    middle->addView(heroCover);

    root->addView(middle);

    // --------------------------------------------------------------- fileiras
    // Uma por aba (jogos, homebrews); so a da aba atual fica visivel.
    rowArea = new brls::Box(brls::Axis::COLUMN);
    rowArea->setHeight(282);
    rowArea->setShrink(0);
    for (int i = 0; i < 2; i++)
    {
        auto* scroll = new brls::HScrollingFrame();
        scroll->setHeight(282);
        scroll->setShrink(0);
        // NATURAL (padrao) so rola a lista quando o proximo jogo nao cabe inteiro
        // na tela, sem trocar o selecionado; CENTERED faz o foco sempre andar.
        scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
        // HScrollingFrame nao aceita padding (chama fatal() no borealis e trava a tela);
        // o espacamento lateral vai no conteudo.
        auto* box = new brls::Box(brls::Axis::ROW);
        box->setHeight(282);
        box->setPadding(0, 64, 0, 64);
        box->setAlignItems(brls::AlignItems::FLEX_END);
        box->setPaddingBottom(10);
        scroll->setContentView(box);
        scroll->setVisibility(i == 0 ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        rowArea->addView(scroll);
        rows[i] = { scroll, box };
    }
    root->addView(rowArea);
    // Foco inicial na fileira (primeiro jogo), nao nas abas.
    root->setDefaultFocusedIndex(root->getChildren().size() - 1);

    // ---------------------------------------------------------------- aba sistema
    // Montada na primeira visita (consulta firmware, espaco livre etc.).
    systemBox = new brls::Box(brls::Axis::COLUMN);
    systemBox->setGrow(1);
    systemBox->setShrink(1);
    systemBox->setPadding(22, 64, 18, 64);
    systemBox->setVisibility(brls::Visibility::GONE);
    root->addView(systemBox);

    // --------------------------------------------------------------- faixa dicas
    auto* hints = new brls::Box(brls::Axis::ROW);
    hints->setHeight(76);
    hints->setShrink(0);
    hints->setPadding(0, 64, 0, 64);
    hints->setBackgroundColor(BAND);
    // Fio de 1 px na tinta a 18%: no tema escuro a faixa quase some contra o fundo.
    hints->setLineColor(nvgRGBAf(INK.r, INK.g, INK.b, 0.18f));
    hints->setLineTop(1);
    hints->setAlignItems(brls::AlignItems::CENTER);
    hints->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* hintsLeft = new brls::Box(brls::Axis::ROW);
    hintsLeft->setAlignItems(brls::AlignItems::CENTER);
    // Icones de botao desenhados (ButtonIcon): A, L, R, Y.
    auto* aHint = makeHint("A", "Abrir");
    aHintLabel  = dynamic_cast<brls::Label*>(aHint->getChildren().back()); // vira "Instalar" no atalho
    hintsLeft->addView(aHint);
    plusHint = makeHint("+", "Opcoes");
    hintsLeft->addView(plusHint);
    hintsLeft->addView(makeHint("-", "Painel"));
    hintsLeft->addView(makeHint("L R", "Trocar aba"));
    moveHint = makeHint("ZL ZR", "Mover");
    hintsLeft->addView(moveHint);
    xHint      = makeHint("X", "Filtrar");
    xHintLabel = dynamic_cast<brls::Label*>(xHint->getChildren().back());
    hintsLeft->addView(xHint);
    clearHint = makeHint("B", "Limpar");
    clearHint->setVisibility(brls::Visibility::GONE);
    hintsLeft->addView(clearHint);
    yHint      = makeHint("Y", "Sistema");
    yHintLabel = dynamic_cast<brls::Label*>(yHint->getChildren().back());
    hintsLeft->addView(yHint);
    // Com menos dicas, mais ar entre elas (36 em vez de 30).
    for (auto* child : hintsLeft->getChildren())
        child->setMarginRight(36);
    refreshYHint();

    // A versao saiu da faixa (esta no atalho Atualizar e nos Ajustes): com a dica do X
    // as dicas nao cabiam e os textos eram cortados ("Ab...", "Siste...").
    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);

    // Abrindo um app: a faixa troca as dicas por "Abrindo X" e uma barra correndo.
    launchStatus = new brls::Box(brls::Axis::ROW);
    launchStatus->setGrow(1);
    launchStatus->setAlignItems(brls::AlignItems::CENTER);
    launchStatus->setVisibility(brls::Visibility::GONE);
    launchLabel = makeLabel("", TEXT_BOLD, 22, INK);
    launchStatus->addView(launchLabel);
    auto* launchNote = makeLabel(tr("pode levar alguns segundos"), TEXT, 18, MUTED);
    launchNote->setMarginLeft(14);
    launchNote->setMarginRight(28);
    launchStatus->addView(launchNote);
    launchStatus->addView(new LoadingBar());

    hintsLeftBox  = hintsLeft;
    hintsRightBox = hintsRight;
    hints->addView(hintsLeft);
    hints->addView(hintsRight);
    hints->addView(launchStatus);
    root->addView(hints);

    // L volta uma aba, R avanca uma aba.
    auto nextTab = [this](brls::View*)
    {
        if (currentTab == Tab::Games)
            switchTab(Tab::Homebrews);
        else if (currentTab == Tab::Homebrews)
            switchTab(Tab::System);
        else
            switchTab(Tab::Games);
        return true;
    };
    auto prevTab = [this](brls::View*)
    {
        if (currentTab == Tab::Games)
            switchTab(Tab::System);
        else if (currentTab == Tab::System)
            switchTab(Tab::Homebrews);
        else
            switchTab(Tab::Games);
        return true;
    };
    root->registerAction("Aba anterior", brls::BUTTON_LB, prevTab);
    root->registerAction("Proxima aba", brls::BUTTON_RB, nextTab);
    root->registerAction("Sistema", brls::BUTTON_Y,
        [this](brls::View*)
        {
            // Igual a HOME original: com um jogo suspenso, Y oferece fechar o jogo.
            if (sysapp::appRunning() && currentTab != Tab::System)
                askCloseRunning();
            else
                switchTab(currentTab == Tab::System ? Tab::Games : Tab::System);
            return true;
        });
    root->registerAction("Voltar", brls::BUTTON_B,
        [this](brls::View*)
        {
            if (currentTab != Tab::System)
            {
                if (!filterActive(currentTab))
                    return false;
                // B com filtro ligado: volta a fileira normal (fora do callback:
                // refazer a fileira apaga a capa que recebeu o botao).
                auto token = alive;
                Tab tab    = currentTab;
                brls::sync([this, token, tab] { if (*token && onTop()) clearFilter(tab); });
                return true;
            }
            switchTab(Tab::Games);
            return true;
        });
    root->registerAction("Filtrar", brls::BUTTON_X,
        [this](brls::View*)
        {
            if (currentTab == Tab::System)
                return false;
            openFilterSheet();
            return true;
        });
    root->registerAction("Painel", brls::BUTTON_BACK,
        [this](brls::View*)
        {
            openQuickPanel();
            return true;
        },
        true);

    // Aviso proprio no canto superior direito (o do borealis aparece sem texto).
    toastBox = new brls::Box(brls::Axis::ROW);
    toastBox->setPositionType(brls::PositionType::ABSOLUTE);
    toastBox->setPositionTop(112);
    toastBox->setPositionRight(64);
    toastBox->setPadding(14, 22, 14, 22);
    toastBox->setCornerRadius(12);
    toastBox->setBackgroundColor(INK);
    toastLabel = makeLabel("", TEXT_BOLD, 20, CREAM);
    toastBox->addView(toastLabel);
    toastBox->setVisibility(brls::Visibility::GONE);
    root->addView(toastBox);

    // Por cima de tudo: so aparece no fim da animacao de abrir um app.
    curtainAnim.reset(0);
    curtain = new Curtain(&curtainAnim);
    root->addView(curtain);

    rebuildRow(Tab::Homebrews);
    rebuildRow(Tab::Games);
    if (!games.empty())
        updateHero(games.front());
    else
    {
        HomeGame empty;
        empty.title    = tr(nsReady ? "Carregando..." : "Vazio"); // a lista chega logo (reloadGames)
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
    updateClock();
    // Primeira leitura das listas, fora da thread da tela.
    if (nsReady)
        reloadGames();
    reloadList(Tab::Homebrews);

    sysapp::Callbacks callbacks;
    callbacks.toast     = [this](const std::string& text) { showToast(text); };
    callbacks.powerMenu = [this] { openPowerMenu(); };
    callbacks.shown = [this]
    {
        brls::Application::requestFrame(); // voltou do jogo: desenha ja, sem esperar mudanca
        dropLeavingLock();
        endLaunch();
        refreshYHint();
        runningToFront();
        // Voltou de um jogo ou app: a lista pode ter mudado sem evento do sistema
        // (instalador que nao avisa). Relê os jogos com a home na frente (updateClock).
        ListLoad& games  = loadFor(Tab::Games);
        games.dirty      = true;
        games.quietTicks = 0;
        // O resto (IPCs de bateria/rede e reabrir o audio) vai para depois do 1o
        // quadro: o sync roda logo apos o frame() desta mesma volta.
        auto token = alive;
        brls::sync(
            [this, token]
            {
                if (!*token)
                    return;
                // Com o jogo na frente o relogio parou: atualiza tudo (bateria e rede inclusas).
                clockTick = 0;
                updateClock();
                // Audio solto no hidden: volta junto com a tela.
                if (auto* player = brls::Application::getAudioPlayer(); player && config::getBool("sounds", true))
                    player->resume(); // se falhar, o player tenta de novo no proximo som
                music::wake();
            });
    };
    callbacks.hidden = []
    {
        // Jogo ou applet na frente: fecha o renderer de efeitos (audren) do HOME, que
        // continuaria mixando a toa. A musica para sozinha (thread confere a frente).
        if (auto* player = brls::Application::getAudioPlayer())
            player->suspend();
    };
    callbacks.appClosed = [this]
    {
        brls::Application::requestFrame(); // badge "rodando" e desenhado no draw, sem invalidate
        dropLeavingLock();
        endLaunch();
        onAppGone();
    };
    callbacks.woke = [this](bool wasInApp)
    {
        brls::Application::requestFrame();
        if (!config::getBool("lock_screen", true))
            return;
        sysapp::log("woke app=%d lock=%d", wasInApp, lockShown);
        if (lockStillUp())
        {
            lockActivity->reveal(); // dormiu com a tela preta: o bloqueio aparece agora
            return;
        }
        if (wasInApp)
            sysapp::bringToFront();
        // Dormiu sem bloqueio (o jogo nao entregou a tela a tempo): entra preto e
        // aparece por cima de tudo, sem mostrar a HOME antes.
        showLock(wasInApp, true);
        if (lockStillUp())
            lockActivity->reveal();
    };
    callbacks.sleeping = [this](bool appFront)
    {
        if (!config::getBool("lock_screen", true))
            return false;
        showLock(appFront, true); // entra preto: nada aparece antes de apagar
        return lockShown;
    };
    callbacks.homePressed = [this]
    {
        if (!lockStillUp())
            return false;
        if (!lockActivity->unlockNow())
            sysapp::log("HOME: bloqueio coberto por outra tela");
        return true;
    };
    callbacks.sdRemoved      = [this] { showToast("Cartao SD removido. Reinicie o console."); };
    callbacks.recordsChanged = [this]
    {
        ListLoad& load  = loadFor(Tab::Games);
        load.dirty      = true;
        load.quietTicks = 0;
    };
    callbacks.gameCardFailed = [this](Result rc)
    {
        char text[80];
        std::snprintf(text, sizeof text, tr("Nao foi possivel ler o cartucho (0x%x)"), (unsigned)rc);
        showToast(text);
    };
    sysapp::init(callbacks);

    applyAudio(false);

    // Bloqueio no boot (so como HOME: rodando como .nro o console ja estava desbloqueado).
    if (sysapp::isHome() && config::getBool("lock_screen", true))
    {
        auto token = alive;
        brls::sync([this, token] {
            if (*token)
                showLock(false);
        });
    }
    clockTimer.setCallback([this] { updateClock(); });
    clockTimer.start(1000);

    // Novidades da versao: uma vez depois de atualizar. Com o bloqueio no topo, espera o
    // desbloqueio (o dialogo ficaria por cima dele).
    auto token = alive;
    if (whats_new::hasPending())
        brls::delay(1200, [this, token] {
            if (!*token)
                return;
            if (lockShown)
                pendingWhatsNew = true;
            else
                whats_new::showAfterUpdate();
        });

    // Confere atualizacao em silencio depois que a rede subir.
    brls::delay(6000, [this, token] {
        if (*token)
            checkUpdate(false);
    });

    // Loja: renova o catalogo (se velho) e o resumo dos selos uma vez por boot, bem
    // depois da checagem de atualizacao para nao disputar a rede.
    brls::delay(20000, [this, token] {
        if (*token)
            refreshStoreSummary();
    });

    return root;
}

// ------------------------------------------------------------------- atualizacao

namespace
{
// So o HOME instalado (exefs.nsp no lugar do qlaunch) se atualiza; rodando como
// .nro/atalho ele apenas avisa, para nao escrever em /atmosphere sem querer.
bool runningAsHome()
{
    return appletGetAppletType() == AppletType_SystemApplet;
}
} // namespace

void HomeActivity::checkUpdate(bool interactive)
{
    if (updateBusy)
    {
        if (interactive)
            showToast("Atualizacao em andamento");
        return;
    }
    updateBusy = true;
    if (interactive && updateValue)
        updateValue->setText(tr("verificando..."));

    auto token = alive;
    brls::async([this, token, interactive] {
        updater::Release release = updater::fetchLatest();
        brls::sync([this, token, interactive, release] {
            if (!*token)
                return;
            updateBusy = false;
            onUpdateChecked(release, interactive);
        });
    });
}

void HomeActivity::onUpdateChecked(const updater::Release& release, bool interactive)
{
    const std::string current = updater::currentVersion();
    if (!release.ok)
    {
        if (updateValue)
            updateValue->setText(i18n::format(tr("versao %s"), current.c_str()));
        if (interactive)
            showToast(release.error);
        return;
    }

    if (!updater::isNewer(release.version, current))
    {
        if (updateValue)
            updateValue->setText(i18n::format(tr("versao %s"), current.c_str()));
        if (interactive)
            showToast(i18n::format(tr("Voce ja tem a versao mais nova (%s)"), current.c_str()));
        return;
    }

    // Ja baixou essa versao (ou uma mais nova) e o usuario escolheu reiniciar depois:
    // nao oferece de novo, so lembra de reiniciar.
    if (!installedUpdate.empty() && !updater::isNewer(release.version, installedUpdate))
    {
        if (updateValue)
            updateValue->setText(i18n::format(tr("instalada: %s (reinicie)"), installedUpdate.c_str()));
        if (interactive)
            confirmAction("Reiniciar agora?",
                i18n::format(tr("A versao %s ja foi instalada e entra em uso depois que o console reiniciar."),
                    installedUpdate.c_str()),
                "Reiniciar agora", false, [this] { doReboot(); }, "Depois");
        return;
    }

    pendingUpdate = release;
    if (updateValue)
        updateValue->setText(i18n::format(tr("nova: %s"), release.version.c_str()));
    if (!interactive)
    {
        showToast(i18n::format(tr("Versao %s disponivel em Sistema > Atualizar"), release.version.c_str()));
        return;
    }
    if (!runningAsHome())
    {
        showToast(i18n::format(tr("Versao %s disponivel. O OTA so instala no HOME instalado."), release.version.c_str()));
        return;
    }
    confirmAction(i18n::format(tr("Atualizar para %s?"), release.version.c_str()),
        i18n::format(tr("Versao instalada: %s. O Switch Home baixa a nova versao do GitHub, "
                        "guarda a atual em exefs.nsp.bak e depois pergunta se voce quer reiniciar."),
            current.c_str()),
        "Atualizar", false, [this] { runUpdate(); });
}

void HomeActivity::runUpdate()
{
    if (updateBusy || !pendingUpdate.ok)
        return;
    updateBusy = true;
    showToast("Baixando atualizacao...");

    auto token                = alive;
    updater::Release release  = pendingUpdate;
    brls::async([this, token, release] {
        std::string error = updater::install(release, [this, token](int percent) {
            brls::sync([this, token, percent] {
                if (!*token)
                    return;
                std::string text = i18n::format(tr("baixando %d%%"), percent);
                if (updateValue)
                    updateValue->setText(text);
                showToast(i18n::format(tr("Baixando atualizacao... %d%%"), percent));
            });
        });
        brls::sync([this, token, release, error] {
            if (!*token)
                return;
            updateBusy = false;
            if (!error.empty())
            {
                if (updateValue)
                    updateValue->setText(i18n::format(tr("nova: %s"), release.version.c_str()));
                showToast(error);
                return;
            }
            installedUpdate = release.version;
            pendingUpdate   = updater::Release {};
            if (updateValue)
                updateValue->setText(i18n::format(tr("instalada: %s (reinicie)"), release.version.c_str()));
            // Console dormiu durante o download: o bloqueio esta no topo e o dialogo
            // ficaria por cima dele. Pergunta depois do desbloqueio.
            if (lockShown)
                pendingRebootPrompt = true;
            else
                showRebootPrompt();
        });
    });
}

void HomeActivity::showRebootPrompt()
{
    pendingRebootPrompt = false;
    if (installedUpdate.empty())
        return;
    auto token          = alive;
    std::string version = installedUpdate;
    confirmAction(i18n::format(tr("Versao %s instalada"), version.c_str()),
        "A nova versao entra em uso depois que o console reiniciar. Jogos abertos serao fechados sem salvar.",
        "Reiniciar agora", false, [this] { doReboot(); }, "Depois",
        [this, token, version] {
            if (*token)
                showToast(i18n::format(tr("Versao %s sera usada no proximo reinicio."), version.c_str()));
        });
}

void HomeActivity::showToast(const std::string& message)
{
    if (!toastBox || !toastLabel)
        return;
    toastLabel->setText(tr(message)); // texto fixo traduz aqui; texto montado ja vem traduzido
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    if (toastDelay)
        brls::cancelDelay(toastDelay);
    toastDelay = brls::delay(3000,
        [this]
        {
            toastDelay = 0;
            if (toastBox)
                toastBox->setVisibility(brls::Visibility::GONE);
        });
}

brls::Box* HomeActivity::makeNavItem(const std::string& text, Tab tab)
{
    auto* wrap = new brls::Box(brls::Axis::COLUMN);
    wrap->setMarginRight(30);
    wrap->setFocusable(true);
    wrap->setHideHighlight(true);

    bool active = (tab == currentTab);
    auto* label = makeLabel(tr(text), DISPLAY_BOLD, 32, active ? INK : MUTED);
    wrap->addView(label);

    auto* underline = new brls::Box(brls::Axis::ROW);
    underline->setHeight(4);
    underline->setMarginTop(6);
    underline->setBackgroundColor(INK);
    underline->setVisibility(active ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    wrap->addView(underline);

    wrap->registerClickAction(
        [this, tab](brls::View*)
        {
            switchTab(tab);
            return true;
        });
    wrap->addGestureRecognizer(new brls::TapGestureRecognizer(wrap, [this, tab] { switchTab(tab); }));

    if (tab == Tab::Games)
        navGamesItem = { wrap, label, underline };
    else if (tab == Tab::Homebrews)
        navHomebrewsItem = { wrap, label, underline };
    else
        navSystemItem = { wrap, label, underline };

    return wrap;
}

brls::Box* HomeActivity::makeCard(const HomeGame& game, size_t index, Tab tab, bool movable)
{
    auto* card = new brls::Box(brls::Axis::COLUMN);
    card->setMarginRight(18);
    card->setAlignItems(brls::AlignItems::CENTER);

    auto* name = makeLabel(game.title, TEXT_BOLD, 19, INK);
    name->setMarginTop(14);

    // So a capa e focavel: o seletor azul fica em volta da imagem e o nome fica fora.
    auto* cover = new CoverBox(card, name);
    cover->programId = game.programId;
    cover->nroPath   = game.nroPath;
    cover->pinned    = game.pinned;
    cover->missing   = game.missing;
    cover->favorite  = isFavorite(tab, game);
    cover->updatable    = game.storeUpdate;
    cover->storeUpdates = game.store ? game.storeUpdates : 0;
    if (!game.shortcutId.empty())
    {
        cover->badge = game.site ? "SITE" : "ATALHO";
        cover->globe = game.site;
    }
    cover->setCornerRadius(10);
    cover->setBackgroundColor(game.color);
    cover->setClipsToBounds(true);
    cover->setAlignItems(brls::AlignItems::CENTER);
    cover->setJustifyContent(brls::JustifyContent::CENTER);
    cover->setFocusable(true);
    cover->setHighlightPadding(6); // anel na tinta por fora da faixa creme do CoverBox
    cover->setHighlightCornerRadius(15);
    cover->setHideHighlightBackground(true);
    cover->setRowStyle(movable);

    // Sem textura ainda: mostra o monograma e decodifica o icone em segundo plano
    // (antes decodificava todos os JPEGs aqui, travando a tela ao montar a fileira).
    // Grade de uma pasta aberta (movable=false) fica fora da fileira que o applyIcon
    // atualiza: ali decodifica na hora, como antes (poucos itens, pedido do usuario).
    HomeGame& entry = listFor(tab)[index];
    int texture     = movable ? entry.texture : textureFor(entry);
    if (!texture)
        queueIcons();
    if (!texture && game.site)
        ; // site sem capa propria: o CoverBox desenha o globo
    else if (!texture && !game.missing) // nao instalado: a capa so tem o "INSTALAR" desenhado
    {
        auto* mono = makeLabel(game.monogram, DISPLAY, 44, nvgRGBA(255, 255, 255, 210));
        mono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        cover->addView(mono);
    }
    else
    {
        auto* img = new TextureView(texture, 10);
        img->setDimensions(COVER_SMALL, COVER_SMALL);
        cover->image = img;
        cover->addView(img);
    }
    card->addView(cover);
    card->addView(name);

    cover->getFocusEvent()->subscribe(
        [this, index, tab](brls::View*)
        {
            const auto& list = tab == Tab::Games ? games : homebrews;
            if (index < list.size())
                updateHero(list[index]);
        });
    cover->registerClickAction(
        [this, index, tab](brls::View*)
        {
            const auto& list = tab == Tab::Games ? games : homebrews;
            if (index < list.size())
                launch(list[index]);
            return true;
        });

    // + abre o painel Opcoes do item, como no HOME original.
    cover->registerAction("Opcoes", brls::BUTTON_START,
        [this, index, tab](brls::View*)
        {
            openOptions(index, tab);
            return true;
        });
    // ZL/ZR mudam a posicao do item na fileira (a ordem fica salva).
    // moveItem refaz a fileira e apaga esta capa; o borealis ainda usa a capa e a
    // acao depois que o callback volta, entao a mudanca fica para depois (sync).
    // Atalho fixo nao se move: fica sempre no primeiro lugar. Com filtro ligado a
    // ordem mostrada nao e a propria: ZL/ZR ficam desligados.
    if (movable && !game.pinned && !filterActive(tab))
    {
        auto token = alive;
        cover->registerAction("Mover", brls::BUTTON_LT,
            [this, token, index, tab](brls::View*)
            {
                brls::sync([this, token, index, tab] { if (*token && onTop()) moveItem(index, tab, -1); });
                return true;
            },
            true);
        cover->registerAction("Mover", brls::BUTTON_RT,
            [this, token, index, tab](brls::View*)
            {
                brls::sync([this, token, index, tab] { if (*token && onTop()) moveItem(index, tab, +1); });
                return true;
            },
            true);
    }

    // Toque: o primeiro toque seleciona; tocar de novo na capa ja selecionada abre o jogo.
    auto touch = std::make_shared<std::pair<bool, bool>>(false, false); // (tocando, ja estava focada)
    cover->addGestureRecognizer(new brls::TapGestureRecognizer(
        [this, cover, index, tab, touch](brls::TapGestureStatus status, brls::Sound* sound)
        {
            switch (status.state)
            {
                case brls::GestureState::UNSURE:
                case brls::GestureState::START:
                    if (!touch->first)
                    {
                        touch->first  = true;
                        touch->second = brls::Application::getCurrentFocus() == cover;
                        brls::Application::giveFocus(cover);
                    }
                    break;
                case brls::GestureState::END:
                {
                    bool open    = touch->second;
                    touch->first = false;
                    if (open)
                    {
                        const auto& list = tab == Tab::Games ? games : homebrews;
                        if (index < list.size())
                            launch(list[index]);
                    }
                    break;
                }
                case brls::GestureState::FAILED:
                case brls::GestureState::INTERRUPTED:
                    touch->first = false;
                    break;
                default:
                    break;
            }
        }));

    return card;
}

brls::Box* HomeActivity::makeKeyCap(const std::string& key)
{
    auto* cap = new brls::Box(brls::Axis::ROW);
    cap->setHeight(30);
    cap->setMinWidth(30);
    cap->setPadding(0, 8, 0, 8);
    cap->setCornerRadius(7);
    cap->setBorderColor(INK);
    cap->setBorderThickness(2);
    cap->setAlignItems(brls::AlignItems::CENTER);
    cap->setJustifyContent(brls::JustifyContent::CENTER);
    auto* label = makeLabel(key, TEXT_BOLD, 14, INK);
    label->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    cap->addView(label);
    return cap;
}

brls::Box* HomeActivity::makeHint(const std::string& key, const std::string& text)
{
    auto* hint = new brls::Box(brls::Axis::ROW);
    hint->setAlignItems(brls::AlignItems::CENTER);
    hint->setMarginRight(30);
    // "L R" vira dois icones lado a lado; cada um e tocavel (L e R fazem coisas
    // diferentes). Com um botao so, a dica inteira (icone + texto) e tocavel.
    std::vector<std::string> keys;
    size_t start = 0;
    while (start < key.size())
    {
        size_t end = key.find(' ', start);
        if (end == std::string::npos)
            end = key.size();
        keys.push_back(key.substr(start, end - start));
        start = end + 1;
    }
    for (size_t i = 0; i < keys.size(); i++)
    {
        auto* icon = new ButtonIcon(keys[i]);
        int button = hintButton(keys[i]);
        if (keys.size() > 1 && button >= 0)
        {
            // ButtonIcon e uma View nao focavel (o hitTest ignora); a Box recebe o toque.
            auto* hit = new brls::Box(brls::Axis::ROW);
            hit->setAlignItems(brls::AlignItems::CENTER);
            if (i > 0)
                hit->setMarginLeft(6);
            hit->addView(icon);
            hit->addGestureRecognizer(hintTap(button));
            hint->addView(hit);
        }
        else
        {
            if (i > 0)
                icon->setMarginLeft(6);
            hint->addView(icon);
        }
    }
    if (keys.size() == 1 && hintButton(keys[0]) >= 0)
        hint->addGestureRecognizer(hintTap(hintButton(keys[0])));
    auto* label = makeLabel(tr(text), TEXT, 20, INK);
    label->setMarginLeft(9);
    hint->addView(label);
    return hint;
}

void HomeActivity::rebuildRow(Tab tab)
{
    Row& row = rowFor(tab);
    if (!row.box)
        return;

    // O cartao focado vai ser destruido: tira o foco antes (so com a home no topo).
    if (tab == currentTab)
        dropFocus();
    row.box->clearViews(true);

    const auto& list = listFor(tab);
    if (tab == currentTab)
        refreshFilterBar();

    // Filtro ligado: fileira plana na ordem escolhida (itens de pastas aparecem soltos).
    if (filterActive(tab))
    {
        auto shownItems = filteredIndices(tab);
        for (size_t i : shownItems)
            row.box->addView(makeCard(list[i], i, tab));
        if (shownItems.empty())
            row.box->addView(makeLabel(tr(list.empty() ? "Carregando..." : "Nada com este filtro. B limpa o filtro."),
                TEXT, 20, MUTED));
        row.box->setDefaultFocusedIndex(0);
        return;
    }

    // Itens de uma pasta viram um unico cartao, na posicao do primeiro deles.
    std::vector<std::string> shown;
    const auto folders = folderMap(tab);
    for (size_t i = 0; i < list.size(); i++)
    {
        auto found         = folders.find(keyFor(list[i]));
        std::string folder = found == folders.end() ? std::string() : found->second;
        if (folder.empty())
        {
            row.box->addView(makeCard(list[i], i, tab));
            continue;
        }
        if (std::find(shown.begin(), shown.end(), folder) != shown.end())
            continue;
        shown.push_back(folder);
        row.box->addView(makeFolderCard(folder, tab));
    }

    if (list.empty())
    {
        // Primeira leitura ainda em segundo plano (boot): nao diz que esta vazio.
        bool firstLoad = loadFor(tab).gen == 0 && (tab == Tab::Homebrews || nsReady);
        row.box->addView(makeLabel(tr(firstLoad ? "Carregando..."
                : tab == Tab::Games            ? "Nenhum jogo instalado."
                                               : "Nenhum .nro em sdmc:/switch."),
            TEXT, 20, MUTED));
    }
    row.box->setDefaultFocusedIndex(0);
    CoverBox::lightDefault(row.box, heroProgramId, heroNroPath);
}

void HomeActivity::switchTab(Tab tab)
{
    if (tab == currentTab)
        return;

    bool forward = (int)tab > (int)currentTab;
    currentTab   = tab;
    refreshYHint();
    refreshFilterBar();
    if (aHintLabel)
        aHintLabel->setText(tr("Abrir")); // o destaque da aba nova ajusta (Instalar no atalho)

    auto setNav = [this](NavItem& item, bool active)
    {
        if (item.label)
            item.label->setTextColor(active ? INK : MUTED);
        if (item.underline)
            item.underline->setVisibility(active ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    };
    setNav(navGamesItem, tab == Tab::Games);
    setNav(navHomebrewsItem, tab == Tab::Homebrews);
    setNav(navSystemItem, tab == Tab::System);

    bool system = (tab == Tab::System);
    if (system && !systemBuilt)
        buildSystemTab();

    auto show = [](brls::View* view, bool visible)
    {
        if (view)
            view->setVisibility(visible ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    };
    show(heroSection, !system);
    show(rowArea, !system);
    show(rows[0].scroll, tab == Tab::Games);
    show(rows[1].scroll, tab == Tab::Homebrews);
    show(systemBox, system);
    animateTab(forward);
    refreshCapture(); // Sistema e Homebrews nao mostram captura

    if (system)
    {
        if (systemFirstRow)
            brls::Application::giveFocus(systemFirstRow);
        return;
    }

    const auto& list = listFor(tab);
    if (list.empty())
    {
        HomeGame empty;
        empty.title    = tr("Vazio");
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
    focusRow(tab);
}

// Entrada da aba: o conteudo novo aparece deslizando 48 px e saindo do transparente.
void HomeActivity::animateTab(bool forward)
{
    std::vector<brls::View*> targets;
    if (currentTab == Tab::System)
        targets = { systemBox };
    else
        targets = { heroSection, rowArea };

    const float offset = forward ? 48.0f : -48.0f;
    auto apply = [this, targets, offset]
    {
        float t = tabAnim.getValue();
        for (brls::View* view : targets)
        {
            if (!view)
                continue;
            view->setAlpha(t);
            view->setTranslationX(offset * (1.0f - t));
        }
    };

    tabAnim.stop();
    tabAnim.reset(0.0f);
    tabAnim.addStep(1.0f, 200, brls::EasingFunction::quadraticOut);
    tabAnim.setTickCallback(apply);
    tabAnim.setEndCallback([apply](bool) { apply(); });
    apply();
    tabAnim.start();
}

// Tamanho ocupado (0 se falhar). Sem membros: roda em qualquer thread.
uint64_t HomeActivity::occupiedSize(uint64_t programId)
{
    // 4 entradas {storage, pad[7], app, patch, aoc}.
    NsApplicationOccupiedSize occupied = {};
    if (R_FAILED(nsCalculateApplicationOccupiedSize(programId, &occupied)))
        return 0;
    uint64_t total = 0;
    for (int e = 0; e < 4; e++)
    {
        const u64* sizes = (const u64*)(occupied.unk_x0 + e * 0x20 + 8);
        total += sizes[0] + sizes[1] + sizes[2];
    }
    return total;
}

void HomeActivity::ensureSize(const HomeGame& game)
{
    if (game.sizeKnown || game.programId == 0 || !nsReady)
        return;
    game.sizeKnown = true;
    game.sizeBytes = occupiedSize(game.programId);
}

void HomeActivity::requestSize(const HomeGame& game)
{
    if (game.sizeKnown || game.sizePending || game.programId == 0 || !nsReady)
        return;
    if (sizeBusy)
    {
        sizeWanted = game.programId; // so o ultimo em foco importa
        return;
    }
    sizeBusy         = true;
    game.sizePending = true;
    uint64_t id      = game.programId;
    auto token       = alive;
    brls::async(
        [this, token, id]
        {
            uint64_t size = occupiedSize(id);
            brls::sync(
                [this, token, id, size]
                {
                    if (!*token)
                        return;
                    sizeBusy = false;
                    // A lista pode ter sido trocada: procura o jogo de novo pelo ID.
                    for (auto& game : games)
                    {
                        if (game.programId != id)
                            continue;
                        game.sizePending = false;
                        if (!game.sizeKnown)
                        {
                            game.sizeKnown = true;
                            game.sizeBytes = size;
                            if (size && heroProgramId == id && currentTab == Tab::Games)
                                updateHero(game); // mostra o chip TAMANHO
                        }
                        break;
                    }
                    uint64_t next = sizeWanted;
                    sizeWanted    = 0;
                    if (next)
                        for (auto& game : games)
                            if (game.programId == next)
                            {
                                requestSize(game);
                                break;
                            }
                });
        });
}

void HomeActivity::updateHero(const HomeGame& game)
{
    heroProgramId = game.nroPath.empty() ? game.programId : 0;
    heroNroPath   = game.nroPath;
    requestSize(game);
    refreshCapture();
    // Atalho do Equinox sem o .nro no cartao: destaque explica a instalacao.
    bool installing = game.missing && equinoxInstalling;
    if (heroEyebrow)
    {
        if (game.missing)
        {
            char text[48];
            if (installing && CoverBox::installPercent >= 0)
                std::snprintf(text, sizeof text, tr("INSTALANDO  -  %d%%"), CoverBox::installPercent);
            else
                std::snprintf(text, sizeof text, "%s", tr(installing ? "INSTALANDO" : "NAO INSTALADO"));
            heroEyebrow->setText(text);
        }
        else if ((game.programId && game.programId == sysapp::runningProgramId())
            || (!game.nroPath.empty() && game.nroPath == runningEntry()))
            heroEyebrow->setText(tr("EM EXECUCAO  -  A VOLTA PARA O JOGO"));
        else if (game.store)
            heroEyebrow->setText(tr("LOJA DE HOMEBREWS"));
        else if (!game.shortcutId.empty())
            heroEyebrow->setText(tr(game.site ? "ATALHO DE SITE" : "ATALHO DE HOMEBREW"));
        else if (game.storeUpdate)
            heroEyebrow->setText(tr("ATUALIZACAO NA LOJA"));
        else
            heroEyebrow->setText(tr(currentTab == Tab::Games ? "JOGO SELECIONADO" : "HOMEBREW SELECIONADO"));
        heroEyebrow->setTextColor(game.missing && !installing ? nvgRGB(0xd9, 0x2b, 0x1e)
                : game.storeUpdate && game.shortcutId.empty()  ? storeTeal()
                                                                : MUTED);
    }
    if (aHintLabel)
        aHintLabel->setText(tr(installing ? "Cancelar download"
                : game.missing             ? "Instalar"
                : game.store               ? "Abrir loja"
                : game.site                ? "Abrir site"
                                           : "Abrir"));
    if (heroCover)
        heroCover->setBackgroundColor(game.color);
    if (heroMono)
        heroMono->setText(game.monogram);
    if (heroTitle)
        heroTitle->setText(upper(game.title));
    if (heroStudio)
    {
        if (installing)
            heroStudio->setText(tr("Baixando do GitHub. Aperte A para cancelar."));
        else if (game.store && game.storeCatalog > 0)
            heroStudio->setText(game.studio + "  \xC2\xB7  " + i18n::format(tr("%d apps"), game.storeCatalog));
        else
            heroStudio->setText(game.studio);
    }

    std::pair<const char*, std::string> info[4];
    int count = 0;
    int tealChip = -1;  // rotulo em verde-azulado: atualizacao disponivel na loja
    if (game.store)
    {
        // Loja: so os numeros do resumo salvo (nada de rede ao mudar o foco).
        if (game.storeUpdates > 0)
            tealChip = count;
        info[count++] = { "ATUALIZACOES", game.storeUpdates > 0
                ? i18n::format(tr(game.storeUpdates == 1 ? "%d disponivel" : "%d disponiveis"), game.storeUpdates)
                : std::string(tr("Tudo em dia")) };
        info[count++] = { "INSTALADOS PELA LOJA", std::to_string(game.storeInstalled) };
        std::string catalog;
        if (game.storeTime <= 0)
            catalog = tr("ainda nao baixado");
        else
        {
            long hours = (long)((std::time(nullptr) - game.storeTime) / 3600);
            if (hours < 1)
                catalog = tr("atualizado agora");
            else if (hours < 48)
                catalog = i18n::format(tr("atualizado ha %d h"), (int)hours);
            else
                catalog = i18n::format(tr("atualizado ha %d dias"), (int)(hours / 24));
        }
        info[count++] = { "CATALOGO", catalog };
    }
    if (game.storeUpdate && !game.store && game.shortcutId.empty() && !game.storeVersion.empty())
        tealChip = count, info[count++] = { "NA LOJA", game.storeVersion };
    if (game.missing)
    {
        info[count++] = { "ORIGEM", std::string("github.com/") + EQUINOX_REPO };
        info[count++] = { "DESTINO", "/switch/Equinox/" };
    }
    // Atalho: diz o que abre em vez de tamanho e arquivo (o caminho falso nao existe).
    const bool shortcut = !game.shortcutId.empty();
    if (shortcut && game.site)
    {
        info[count++] = { "ABRE EM", tr("Navegador do Switch") };
        info[count++] = { "ENDERECO", game.target };
    }
    else if (shortcut)
    {
        std::string path = game.target;
        if (path.rfind("sdmc:", 0) == 0)
            path = path.substr(5);
        info[count++] = { "ABRE", path };
        info[count++] = { "ARGUMENTOS", game.args.empty() ? std::string(tr("Nenhum")) : game.args };
    }
    if (!game.version.empty() && !shortcut)
        info[count++] = { "VERSAO", game.version };
    if (game.sizeBytes > 0 && !shortcut)
        info[count++] = { "TAMANHO", formatSize(game.sizeBytes) };
    if (game.playMinutes > 0)
        info[count++] = { "TEMPO DE JOGO", formatPlaytime(game.playMinutes) };
    // Perfil de desempenho salvo no sys-clk (so jogos; homebrew usa o perfil do jogo hospedeiro).
    int perfChip = -1;
    if (game.nroPath.empty() && !game.missing && game.programId && count < 4)
    {
        const sysclk::TitleProfiles* profiles = perfProfile(game.programId);
        if (profiles && perfprofile::anySet(*profiles))
        {
            int mode = perfMode();
            perfChip = count, info[count++] = { "DESEMPENHO",
                perfprofile::modeSet(*profiles, mode) ? perfprofile::presetName(*profiles, mode)
                                                      : std::string(tr("Padrao neste modo")) };
        }
    }
    // Conquistas do Greeny (opcional): vazio se desligado ou o jogo nao tem.
    greeny::Summary achievements = greeny::summary(game.nroPath.empty() ? game.programId : 0);
    int greenyChip               = -1;
    if (achievements.any() && count < 4)
        greenyChip = count, info[count++] = { "CONQUISTAS",
            std::to_string(achievements.unlocked) + "/" + std::to_string(achievements.total) + "  \xC2\xB7  "
                + std::to_string(achievements.points) + " pts" };
    if (game.lastPlayed > 0 && count < 4)
        info[count++] = { "ULTIMA VEZ", formatDate(game.lastPlayed) };
    if (!game.nroPath.empty() && !game.missing && !shortcut && !game.store && count < 3)
    {
        std::string path = game.nroPath;
        if (path.rfind("sdmc:", 0) == 0)
            path = path.substr(5);
        info[count++] = { "ARQUIVO", path };
    }
    for (int i = 0; i < 4; i++)
    {
        Chip& chip = heroChips[i];
        if (!chip.box)
            continue;
        if (i < count)
        {
            chip.label->setText(tr(info[i].first));
            chip.value->setText(info[i].second);
            chip.box->setVisibility(brls::Visibility::VISIBLE);
            bool isGreeny = i == greenyChip;
            // Conquistas na tinta como os outros selos: a cor fica so no trofeu.
            chip.label->setTextColor(i == perfChip ? nvgRGB(0x2f, 0x9a, 0x3c)
                    : i == tealChip            ? storeTeal()
                                               : MUTED);
            chip.value->setTextColor(i == tealChip ? storeTeal() : INK);
            if (chip.trophy)
            {
                chip.trophy->setVisibility(isGreeny ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
                if (isGreeny)
                    static_cast<TrophyIcon*>(chip.trophy)->setKind(
                        achievements.unlocked >= achievements.total ? TrophyIcon::Platinum : TrophyIcon::Gold);
            }
            if (chip.track)
            {
                chip.track->setVisibility(isGreeny ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
                if (isGreeny)
                    chip.fill->setWidth(150.0f * achievements.unlocked / achievements.total);
            }
        }
        else
            chip.box->setVisibility(brls::Visibility::GONE);
    }

    if (heroIcon)
    {
        static_cast<TextureView*>(heroIcon)->setTexture(game.texture);
        heroIcon->setVisibility(game.texture ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        if (heroMono)
            heroMono->setVisibility(game.texture ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    }
}

const sysclk::TitleProfiles* HomeActivity::perfProfile(uint64_t programId)
{
    auto found = perfCache.find(programId);
    if (found != perfCache.end())
        return &found->second;
    // Sem sys-clk (ou API diferente) espera 5 s antes de tentar de novo: nada de IPC a cada foco.
    uint64_t now = armGetSystemTick();
    if (now < perfRetryTick)
        return nullptr;
    sysclk::TitleProfiles profiles {};
    if (!perfprofile::read(programId, profiles))
    {
        perfRetryTick = now + armNsToTicks(5000000000ULL);
        return nullptr;
    }
    return &perfCache.emplace(programId, profiles).first->second;
}

int HomeActivity::perfMode()
{
#ifdef __SWITCH__
    if (appletGetOperationMode() == AppletOperationMode_Console)
        return 2;
    PsmChargerType charger = PsmChargerType_Unconnected;
    if (psmReady)
        psmGetChargerType(&charger);
    return charger != PsmChargerType_Unconnected ? 1 : 0;
#else
    return 0;
#endif
}

void HomeActivity::launch(const HomeGame& game)
{
    if (game.store)
    {
        openStore("");
        return;
    }
    if (game.missing)
    {
        askInstallEquinox();
        return;
    }
    if (game.site)
    {
        openSite(game.target);
        return;
    }
    if (!game.nroPath.empty())
    {
        openHomebrew(game);
        return;
    }
    if (game.programId == 0)
        return;

    if (!sysapp::isHome())
    {
        showToast("Abrir jogos so funciona com o Switch Home instalado como HOME");
        return;
    }

    // Mesmo jogo em segundo plano: so volta para ele.
    uint64_t running = sysapp::runningProgramId();
    if (running == game.programId)
    {
        Result rc = sysapp::resumeApplication();
        if (R_FAILED(rc))
        {
            char msg[96];
            std::snprintf(msg, sizeof msg, tr("Falha ao voltar ao jogo (0x%x)"), (unsigned)rc);
            showToast(msg);
        }
        return;
    }

    uint64_t id       = game.programId;
    std::string title = game.title;
    if (sysapp::appRunning())
    {
        std::string current = runningTitle();
        confirmAction(i18n::format(tr("Fechar %s?"), current.c_str()),
            i18n::format(tr("Para abrir %s, %s sera fechado. O progresso que nao foi salvo sera perdido."), title.c_str(),
                current.c_str()),
            "Fechar e abrir", false, [this, id, title] { startGame(id, title); });
        return;
    }
    startGame(id, title);
}

// A no atalho do Equinox nao instalado: confirma e baixa. Baixando: A pergunta se cancela.
void HomeActivity::askInstallEquinox()
{
    if (equinoxInstalling)
    {
        auto cancel = equinoxCancel;
        confirmAction("Cancelar o download?", "O Equinox nao sera instalado. Da para tentar de novo depois.",
            "Cancelar download", false,
            [cancel] {
                if (cancel)
                    cancel->store(true);
            },
            "Continuar");
        return;
    }
    confirmAction("Instalar o Equinox?",
        i18n::format(tr("Baixa a versao mais recente do GitHub (%s) e salva em /switch/Equinox/Equinox.nro."),
            EQUINOX_REPO),
        "Instalar", false, [this] { installEquinox(); });
}

void HomeActivity::installEquinox()
{
    if (equinoxInstalling)
        return;
    equinoxInstalling          = true;
    equinoxCancel              = std::make_shared<std::atomic<bool>>(false);
    CoverBox::installPercent   = 0;
    auto token                 = alive;
    auto cancel                = equinoxCancel;
    // Destaque e faixa de dicas so mudam se o atalho for o item mostrado agora.
    auto refresh = [this] {
        if (currentTab != Tab::Homebrews || heroNroPath != EQUINOX_PATH)
            return brls::Application::requestFrame();
        auto it = std::find_if(homebrews.begin(), homebrews.end(),
            [](const HomeGame& g) { return g.missing && g.nroPath == EQUINOX_PATH; });
        if (it != homebrews.end())
            updateHero(*it);
        brls::Application::requestFrame();
    };
    refresh();

    brls::async([this, token, cancel, refresh] {
        std::string error = updater::installNroAsset(EQUINOX_REPO, EQUINOX_ASSET, EQUINOX_PATH,
            [token, refresh](int percent) {
                brls::sync([token, refresh, percent] {
                    if (!*token)
                        return;
                    CoverBox::installPercent = percent;
                    refresh();
                });
            },
            cancel.get());
        brls::sync([this, token, error, refresh] {
            if (!*token)
                return;
            equinoxInstalling        = false;
            equinoxCancel.reset();
            CoverBox::installPercent = -1;
            refresh();
            showToast(error.empty() ? "Equinox instalado" : error);
            if (error.empty())
                reloadList(Tab::Homebrews); // o atalho vira o Equinox de verdade
        });
    });
}

void HomeActivity::startGame(uint64_t programId, const std::string& title)
{
    AccountUid uid = currentUid;
    beginLaunch(
        title,
        // Criar os saves e lento (ns + fs): roda fora da thread da tela.
        [programId, uid]
        {
            // O qlaunch (e o uLaunch) barram o jogo quando o ns pede uma atualizacao.
            // Aqui o jogo abre mesmo assim; o resultado fica no log para diagnostico.
            Result version = nsCheckApplicationLaunchVersion(programId);
            if (R_FAILED(version))
                sysapp::log("launch %016lx: ns pede atualizacao (0x%x), abrindo mesmo assim", programId,
                    (unsigned)version);
            sysapp::prepareLaunch(programId, accountUidIsValid(&uid) ? &uid : nullptr);
        },
        [this, programId, title, uid]
        {
            Result rc = sysapp::launchApplication(programId, accountUidIsValid(&uid) ? &uid : nullptr);
            if (R_FAILED(rc))
            {
                endLaunch();
                char msg[160];
                std::snprintf(msg, sizeof msg, tr("Falha ao abrir %s (0x%x)"), title.c_str(), (unsigned)rc);
                showToast(msg);
            }
        });
}

void HomeActivity::beginLaunch(const std::string& title, std::function<void()> prepare, std::function<void()> action)
{
    if (launching)
        return;
    launching    = true;
    launchAction = std::move(action);
    unsigned gen = ++launchGen;
    CoverBox::loading = dynamic_cast<CoverBox*>(brls::Application::getCurrentFocus());
    launchLabel->setText(i18n::format(tr("Abrindo %s"), title.c_str()));
    hintsLeftBox->setVisibility(brls::Visibility::GONE);
    hintsRightBox->setVisibility(brls::Visibility::GONE);
    launchStatus->setVisibility(brls::Visibility::VISIBLE);
    setLaunchDim(true);

    // Dois passos rodam juntos: a animacao minima (para o "Abrindo" ser visto) e o
    // preparo fora da thread da tela. Quando os dois acabam, a tela escurece e o app abre.
    // Jogo aberto (o usuario ja confirmou "Fechar e abrir") ou ainda fechando: fecha
    // sem travar a tela, como mais um passo. Fechar pode levar ate 20 s (o jogo salva).
    bool mustClose = sysapp::isHome() && (sysapp::appRunning() || sysapp::appClosing());
    launchSteps    = (prepare ? 2 : 1) + (mustClose ? 1 : 0);
    if (mustClose)
        launchLabel->setText(sysapp::appRunning() ? i18n::format(tr("Fechando %s"), runningTitle().c_str())
                                                  : std::string(tr("Fechando o jogo anterior")));
    launchAnim.reset(0);
    launchAnim.addStep(1, 700, brls::EasingFunction::linear);
    launchAnim.setEndCallback(
        [this, gen](bool)
        {
            if (gen == launchGen)
                finishLaunchStep();
        });
    launchAnim.start();

    if (prepare)
        brls::async(
            [this, gen, prepare]
            {
                prepare();
                brls::sync(
                    [this, gen]
                    {
                        if (gen == launchGen)
                            finishLaunchStep();
                    });
            });

    if (mustClose)
    {
        auto token = alive;
        sysapp::closeApplicationAsync(
            [this, token, gen, title](bool gone)
            {
                if (!*token || gen != launchGen)
                    return;
                // O jogo nao saiu nem com terminate: abrir outro so falharia (o
                // sistema recusa o segundo app) depois de ~20 s.
                if (!gone)
                {
                    onAppGone(); // o handle ja foi solto: destaque volta a "JOGO SELECIONADO"
                    endLaunch();
                    showToast("O jogo nao fechou");
                    return;
                }
                onAppGone();
                launchLabel->setText(i18n::format(tr("Abrindo %s"), title.c_str()));
                finishLaunchStep();
            });
    }
}

void HomeActivity::finishLaunchStep()
{
    if (!launching || --launchSteps > 0)
        return;
    // Escurece ate o preto: o sistema segura o ultimo quadro do HOME ate o app
    // desenhar, entao esse quadro precisa ser so preto (sem HOME por cima do jogo).
    unsigned gen = launchGen;
    // O destaque azul e desenhado depois de toda a tela: sem isso ele fica por cima
    // do preto ate o jogo aparecer.
    launchFocus = brls::Application::getCurrentFocus();
    if (launchFocus)
        launchFocus->setHideHighlight(true);
    curtainAnim.reset(0);
    curtainAnim.addStep(1, 260, brls::EasingFunction::quadraticIn);
    curtainAnim.setEndCallback(
        [this, gen](bool)
        {
            if (gen != launchGen || !launching)
                return;
            // Um quadro todo preto ja foi para a tela; agora abre o app.
            brls::sync(
                [this, gen]
                {
                    if (gen == launchGen && launching && launchAction)
                    {
                        auto action = launchAction;
                        action();
                    }
                });
        });
    curtainAnim.start();
}

void HomeActivity::endLaunch()
{
    if (!launching)
        return;
    launching = false;
    ++launchGen;
    launchAction = nullptr;
    launchAnim.stop();
    curtainAnim.stop();
    curtainAnim.reset(0);
    // So mexe no item se ele ainda e o focado (a fileira pode ter sido refeita).
    if (launchFocus && launchFocus == brls::Application::getCurrentFocus())
        launchFocus->setHideHighlight(false);
    launchFocus       = nullptr;
    CoverBox::loading = nullptr;
    launchStatus->setVisibility(brls::Visibility::GONE);
    hintsLeftBox->setVisibility(brls::Visibility::VISIBLE);
    hintsRightBox->setVisibility(brls::Visibility::VISIBLE);
    setLaunchDim(false);
    refreshYHint(); // "Fechar e abrir" que falhou: o jogo antigo ja foi fechado
}

void HomeActivity::setLaunchDim(bool on)
{
    if (heroSection)
        heroSection->setAlpha(on ? 0.35f : 1.0f);
    brls::View* keep = CoverBox::loading ? CoverBox::loading->getParent() : nullptr;
    for (auto& row : rows)
        if (row.box)
            for (auto* child : row.box->getChildren())
                child->setAlpha(on && child != keep ? 0.45f : 1.0f);
}

void HomeActivity::openHomebrew(const HomeGame& game)
{
    // Atalho de homebrew: abre o .nro de destino com os argumentos salvos.
    const bool shortcut = !game.shortcutId.empty();
    std::string path    = shortcut ? game.target : game.nroPath;
    std::string args    = shortcut ? game.args : "";
    std::string title   = game.title;
    if (shortcut && !config::exists(path.c_str()))
    {
        showToast("O .nro deste atalho nao esta mais no cartao");
        return;
    }

    // Rodando como .nro pelo hbmenu: pede para o hbloader carregar o .nro escolhido.
    if (envHasNextLoad())
    {
        std::string argv = args.empty() ? path : "\"" + path + "\" " + args;
        if (R_FAILED(envSetNextLoad(path.c_str(), argv.c_str())))
        {
            showToast(i18n::format(tr("Falha ao preparar %s"), title.c_str()));
            return;
        }
        brls::Application::quit();
        return;
    }

    // Mesma entrada em segundo plano: so volta para ela. O .nro aberto por um atalho
    // so retoma pelo proprio atalho (outros argumentos = outra abertura).
    if (sysapp::isHome() && !game.nroPath.empty() && game.nroPath == runningEntry())
    {
        sysapp::resumeApplication();
        return;
    }

    // Lembra qual entrada abriu o .nro so na hora de abrir de verdade.
    std::string entry = shortcut ? game.nroPath : "";
    auto start        = [this, path, title, args, entry]
    {
        g_launchEntry  = entry;
        g_launchTarget = path;
        startHomebrew(path, title, args);
    };
    if (sysapp::isHome() && sysapp::appRunning())
    {
        std::string current = runningTitle();
        confirmAction(i18n::format(tr("Fechar %s?"), current.c_str()),
            i18n::format(tr("Para abrir %s, %s sera fechado. O progresso que nao foi salvo sera perdido."), title.c_str(),
                current.c_str()),
            "Fechar e abrir", false, start);
        return;
    }
    start();
}

std::string HomeActivity::runningTitle() const
{
    std::string nro = runningEntry();
    uint64_t id     = sysapp::runningProgramId();
    for (const auto& other : nro.empty() ? games : homebrews)
        if (nro.empty() ? other.programId == id : other.nroPath == nro)
            return other.title;
    return tr(nro.empty() ? "o jogo aberto" : "o homebrew aberto");
}

void HomeActivity::startHomebrew(const std::string& path, const std::string& title, const std::string& args)
{
    beginLaunch(title, nullptr, [this, path, title, args] { runHomebrew(path, title, args); });
}

void HomeActivity::runHomebrew(const std::string& path, const std::string& title, const std::string& args)
{
    // Como HOME: abre o .nro com o carregador proprio (loader/) no lugar de um jogo
    // instalado, igual uLaunch, para ter a memoria toda. O jogo usado e o primeiro
    // da lista; sem jogo instalado (ou se falhar) abre no lugar do Album.
    // Homebrew como DBI/Goldleaf/nxlink precisa do USB: solta enquanto ele roda.
    usbview::stop();
    uint64_t host = hostGame();
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotFound);
    if (host)
        rc = sysapp::launchHomebrewAsApplication(path, host, accountUidIsValid(&currentUid) ? &currentUid : nullptr, args);
    if (R_SUCCEEDED(rc))
        return;
    Result rcApplet = sysapp::launchHomebrew(path, args);
    if (R_FAILED(rcApplet))
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, tr("Falha ao abrir %s (0x%x / 0x%x)"), title.c_str(), (unsigned)rc, (unsigned)rcApplet);
        endLaunch();
        showToast(msg);
        if (config::getBool("usb_view", false))
            usbview::start(); // nada abriu: devolve o USB para a tela no PC
    }
    else if (host)
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, tr("Aberto com pouca memoria (modo jogo falhou: 0x%x)"), (unsigned)rc);
        showToast(msg);
    }
}

uint64_t HomeActivity::hostGame() const
{
    // Jogo escolhido nas configuracoes (se ainda instalado); senao o primeiro da lista.
    uint64_t chosen = config::getU64("host_game", 0);
    if (chosen)
        for (const auto& game : games)
            if (game.programId == chosen)
                return chosen;
    for (const auto& game : games)
        if (game.programId)
            return game.programId;
    return 0;
}

void HomeActivity::freeTextures(std::vector<HomeGame>& list)
{
    NVGcontext* vg = brls::Application::getNVGContext();
    for (auto& game : list)
    {
        if (game.texture)
            nvgDeleteImage(vg, game.texture);
        game.texture = 0;
    }
}

// Le a lista de jogos instalados (ns + estatisticas do pdm). Nao toca em membros
// nem em texturas: pode rodar numa thread de trabalho (reloadGames).
std::vector<HomeGame> HomeActivity::collectGames(bool ready)
{
    std::vector<HomeGame> out;
    if (!ready)
        return out;

    bool pdmReady = R_SUCCEEDED(pdmqryInitialize());

    auto* control = (NsApplicationControlData*)std::malloc(sizeof(NsApplicationControlData));
    if (control)
    {
        NsApplicationRecord records[32];
        s32 offset = 0;
        s32 count  = 0;
        while (R_SUCCEEDED(nsListApplicationRecord(records, 32, offset, &count)) && count > 0)
        {
            offset += count;
            for (s32 i = 0; i < count; i++)
            {
                u64 id = records[i].application_id;
                // Pula applets e titulos de sistema (010000000000xxxx).
                if ((id & 0xFFFFFFFFFFFF0000ULL) == 0x0100000000000000ULL)
                    continue;

                u64 actual = 0;
                if (R_FAILED(nsGetApplicationControlData(NsApplicationControlSource_Storage, id, control,
                        sizeof(NsApplicationControlData), &actual)))
                    continue;

                NacpLanguageEntry* entry = nullptr;
                nacpGetLanguageEntry(&control->nacp, &entry);
                if (!entry || entry->name[0] == '\0')
                    continue;

                HomeGame game;
                game.title     = entry->name;
                game.studio    = entry->author;
                game.programId = id;
                game.monogram  = initials(game.title);
                game.color     = colorFor(id);
                game.version   = control->nacp.display_version;

                size_t iconOffset = offsetof(NsApplicationControlData, icon);
                if (actual > iconOffset)
                    game.icon.assign(control->icon, control->icon + (actual - iconOffset));

                if (pdmReady)
                {
                    PdmPlayStatistics stats = {};
                    if (R_SUCCEEDED(pdmqryQueryPlayStatisticsByApplicationId(id, false, &stats)))
                    {
                        game.playMinutes = stats.playtime / 60000000000ULL;
                        game.lastPlayed  = stats.last_timestamp_user;
                        game.launches    = stats.total_launches;
                    }
                }

                out.push_back(std::move(game));
            }
            if (count < 32)
                break;
        }
        std::free(control);
    }
    if (pdmReady)
        pdmqryExit();

    std::sort(out.begin(), out.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });
    return out;
}

namespace
{
void scanHomebrewDir(const std::string& dir, int depth, std::vector<HomeGame>& out)
{
    DIR* handle = opendir(dir.c_str());
    if (!handle)
        return;

    struct dirent* entry;
    while ((entry = readdir(handle)))
    {
        const char* name = entry->d_name;
        if (name[0] == '.')
            continue;

        // d_type evita um stat() por arquivo no cartao SD.
        if (entry->d_type == DT_DIR)
        {
            if (depth > 0)
                scanHomebrewDir(dir + "/" + name, depth - 1, out);
            continue;
        }

        size_t length = std::strlen(name);
        if (length < 5 || strcasecmp(name + length - 4, ".nro") != 0)
            continue;

        HomeGame game;
        game.title    = std::string(name, length - 4);
        game.studio   = "Homebrew";
        game.nroPath  = dir + "/" + name;
        game.color    = colorFor(std::hash<std::string> {}(game.nroPath));
        game.sizeKnown = true;
        readNroAssets(game);
        game.monogram = initials(game.title);
        out.push_back(std::move(game));
    }

    closedir(handle);
}
} // namespace

// Le os .nro de sdmc:/switch (ate 2 pastas abaixo). Nao toca em membros: roda
// numa thread de trabalho (no boot isto lia o cartao SD antes do primeiro quadro).
std::vector<HomeGame> HomeActivity::collectHomebrews()
{
    std::vector<HomeGame> out;
    scanHomebrewDir("sdmc:/switch", 2, out);

    // Atalhos (shortcuts.ini) entram na mesma fileira, com um caminho falso proprio.
    for (const auto& s : shortcuts::load())
    {
        HomeGame game;
        game.shortcutId = s.id;
        game.site       = s.kind == shortcuts::Kind::Site;
        game.target     = s.target;
        game.args       = s.args;
        game.title      = s.name;
        game.studio     = tr(game.site ? "Atalho de site" : "Atalho de homebrew");
        game.nroPath    = shortcuts::pathFor(s.id);
        game.color      = game.site ? nvgRGB(0x2b, 0x5d, 0x8c) : colorFor(std::hash<std::string> {}(s.target));
        game.sizeKnown  = true;
        if (!game.site)
            readNroAssets(game); // icone e nome do .nro de destino
        game.monogram = initials(game.title);
        out.push_back(std::move(game));
    }
    std::sort(out.begin(), out.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });

    // Atalho fixo do Equinox no primeiro lugar: o .nro instalado (de preferencia no
    // caminho do README) ou, se nao estiver no cartao, um cartao que oferece instalar.
    auto isEquinox = [](const HomeGame& game) {
        size_t slash = game.nroPath.find_last_of('/');
        return strcasecmp(game.nroPath.c_str() + (slash == std::string::npos ? 0 : slash + 1), "Equinox.nro") == 0;
    };
    auto found = std::find_if(out.begin(), out.end(), [](const HomeGame& game) { return game.nroPath == EQUINOX_PATH; });
    if (found == out.end())
        found = std::find_if(out.begin(), out.end(), isEquinox);
    if (found != out.end())
    {
        found->pinned = true;
        std::rotate(out.begin(), found, found + 1);
    }
    else
    {
        HomeGame game;
        game.title     = "Equinox";
        game.studio    = tr("Aperte A para baixar e instalar");
        game.monogram  = "EQ";
        game.nroPath   = EQUINOX_PATH;
        game.color     = nvgRGB(0x3a, 0x2c, 0x5e);
        game.sizeKnown     = true;
        game.customChecked = true; // sem icone: fica o monograma
        game.iconFailed    = true;
        game.pinned        = true;
        game.missing       = true;
        out.insert(out.begin(), std::move(game));
    }

    // Homebrews instalados pela loja: pacote e versao nova (selo ATUALIZAR, + Opcoes).
    store::Summary summary = store::readSummary();
    for (const auto& item : summary.packages)
    {
        if (item.nroPath.empty())
            continue;
        for (auto& game : out)
            if (game.shortcutId.empty() && strcasecmp(game.nroPath.c_str(), item.nroPath.c_str()) == 0)
            {
                game.storePackage = item.name;
                game.storeVersion = item.storeVersion;
                game.storeUpdate  = item.update;
                break;
            }
    }

    // Loja fixa no primeiro lugar (antes do Equinox).
    HomeGame shop;
    shop.title          = tr("Loja");
    shop.studio         = "Homebrew App Store";
    shop.monogram       = "HB";
    shop.nroPath        = STORE_ENTRY;
    shop.color          = nvgRGB(0x28, 0x1f, 0x3f);
    shop.sizeKnown      = true;
    shop.pinned         = true;
    shop.store          = true;
    shop.storeUpdates   = summary.updates;
    shop.storeInstalled = summary.installed;
    shop.storeCatalog   = summary.catalog;
    shop.storeTime      = (int64_t)summary.time;
    out.insert(out.begin(), std::move(shop));
    return out;
}

namespace
{
// setText sempre refaz o layout do texto: so troca quando o valor mudou.
void setTextIfChanged(brls::Label* label, const std::string& text)
{
    if (label && label->getFullText() != text)
        label->setText(text);
}
} // namespace

void HomeActivity::updateClock()
{
    // Lista mudou: recarrega so com a home na frente, sem nada por cima e depois de
    // ~2 s sem evento novo (instalar ou trocar cartucho dispara varios seguidos).
    for (Tab tab : { Tab::Games, Tab::Homebrews })
    {
        ListLoad& load = loadFor(tab);
        if (!load.dirty)
            continue;
        if (++load.quietTicks < 2 || !sysapp::inForeground() || !onTop())
            continue;
        load.dirty = false;
        reloadList(tab);
    }

    // Jogo na frente: ninguem ve o relogio, a bateria nem a rede (pedidos ao psm e
    // ao nifm a cada 15 s a toa). Atualiza ao voltar (callbacks.shown).
    // Servidor do celular fechado: libera a thread (nao espera).
    remote::reap();

    if (!sysapp::inForeground())
        return;

    // Tema automatico: troca quando a hora passa do limite (com a HOME na frente).
    if (theme::isAuto())
    {
        bool want = theme::wantDark();
        if (want != themeWanted)
            applyThemeNow(want);
    }

    std::time_t now = std::time(nullptr);
    std::tm local {};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif

    char timeText[16];
    std::strftime(timeText, sizeof timeText, "%H:%M", &local);
    setTextIfChanged(clockLabel, timeText);

    static const char* weekdays[] = { "dom", "seg", "ter", "qua", "qui", "sex", "sab" };
    static const char* months[]   = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
    static const char* weekdaysEn[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char* monthsEn[]   = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    char dateText[64];
    if (i18n::english())
        std::snprintf(dateText, sizeof dateText, "%s, %s %d", weekdaysEn[local.tm_wday], monthsEn[local.tm_mon], local.tm_mday);
    else
        std::snprintf(dateText, sizeof dateText, "%s, %d de %s", weekdays[local.tm_wday], local.tm_mday, months[local.tm_mon]);
    setTextIfChanged(dateLabel, dateText);

    if ((clockTick % 60) == 59)
        sysapp::log("quadros/s: %u desenhados de %u", (unsigned)brls::Application::getDrawnFPS(),
            (unsigned)brls::Application::getFPS());
    if ((clockTick++ % 15) == 0)
        updateBattery();
}

void HomeActivity::updateBattery()
{
    if (!batteryLabel)
        return;

#ifdef __SWITCH__
    // A rede e independente da bateria: atualiza mesmo sem psm.
    updateNetwork();
    if (!psmReady)
    {
        batteryLabel->setText("");
        return;
    }
    u32 percentage = 0;
    if (R_FAILED(psmGetBatteryChargePercentage(&percentage)))
    {
        batteryLabel->setText("");
        return;
    }
    PsmChargerType charger = PsmChargerType_Unconnected;
    psmGetChargerType(&charger);
    bool charging = charger != PsmChargerType_Unconnected;
    char text[48];
    std::snprintf(text, sizeof text, tr("Bateria %u%%%s"), (unsigned)percentage, charging ? " +" : "");
    setTextIfChanged(batteryLabel, text);
#else
    batteryLabel->setText("");
#endif
}

bool HomeActivity::readNetwork(std::string& type, std::string& ssid, int& strength, std::string& ip)
{
    type.clear();
    ssid.clear();
    ip.clear();
    strength = 0;
#ifdef __SWITCH__
    if (!nifmReady)
        return false;
    NifmInternetConnectionType connType     = (NifmInternetConnectionType)0;
    u32 connStrength                        = 0;
    NifmInternetConnectionStatus connStatus = (NifmInternetConnectionStatus)0;
    if (R_FAILED(nifmGetInternetConnectionStatus(&connType, &connStrength, &connStatus)))
        return false;
    type     = connType == NifmInternetConnectionType_Ethernet ? "Cabo" : "Wi-Fi";
    strength = (int)connStrength;

    NifmNetworkProfileData profile = {};
    if (R_SUCCEEDED(nifmGetCurrentNetworkProfile(&profile)))
    {
        const char* raw = (const char*)profile.wireless_setting_data.ssid;
        size_t len      = std::min<size_t>(profile.wireless_setting_data.ssid_len, sizeof profile.wireless_setting_data.ssid);
        ssid.assign(raw, strnlen(raw, len));
    }
    u32 addr = 0;
    if (R_SUCCEEDED(nifmGetCurrentIpAddress(&addr)) && addr != 0)
    {
        char text[20];
        std::snprintf(text, sizeof text, "%u.%u.%u.%u", addr & 0xFF, (addr >> 8) & 0xFF, (addr >> 16) & 0xFF,
            (addr >> 24) & 0xFF);
        ip = text;
    }
    return connStatus == NifmInternetConnectionStatus_Connected;
#else
    return false;
#endif
}

HomeActivity::NetInfo HomeActivity::readNetInfo()
{
    NetInfo net;
    net.connected = readNetwork(net.type, net.ssid, net.strength, net.ip);
    return net;
}

void HomeActivity::fillNetStats()
{
    if (!netStatValue[0] || !netStatValue[1] || !netStatValue[2])
        return;
    fillNetStats(readNetInfo());
}

void HomeActivity::fillNetStats(const NetInfo& net)
{
    if (!netStatValue[0] || !netStatValue[1] || !netStatValue[2])
        return;
    if (net.connected)
    {
        char signal[16];
        std::snprintf(signal, sizeof signal, tr("%d de 3"), net.strength);
        // net.type fica "Cabo"/"Wi-Fi" (comparado); traduz so na hora de mostrar.
        setTextIfChanged(netStatValue[0], net.type == "Cabo" ? std::string(tr("Cabo")) : (net.ssid.empty() ? net.type : net.ssid));
        setTextIfChanged(netStatValue[1], net.type == "Cabo" ? std::string("-") : std::string(signal));
        setTextIfChanged(netStatValue[2], net.ip.empty() ? std::string("-") : net.ip);
    }
    else
    {
        setTextIfChanged(netStatValue[0], net.type.empty() ? std::string(tr("Sem conexao"))
                                                           : i18n::format(tr("%s desconectado"), tr(net.type).c_str()));
        setTextIfChanged(netStatValue[1], "-");
        setTextIfChanged(netStatValue[2], "-");
    }
}

void HomeActivity::updateNetwork()
{
    // Uma leitura so (3 pedidos ao nifm) para o topo e para o painel da aba Sistema.
    if (!networkLabel && !netStatValue[0])
        return;
    NetInfo net = readNetInfo();
    fillNetStats(net);
    if (!networkLabel)
        return;
    if (!net.connected)
    {
        setTextIfChanged(networkLabel, net.type.empty() ? std::string(tr("Sem rede"))
                                                        : i18n::format(tr("%s desconectado"), tr(net.type).c_str()));
        return;
    }
    // Barras de sinal desenhadas com caracteres simples (a fonte nao tem icones de Wi-Fi).
    std::string bars;
    for (int i = 0; i < 3; i++)
        bars += i < net.strength ? "|" : ".";
    setTextIfChanged(networkLabel,
        net.type == "Cabo" ? std::string(tr("Cabo conectado")) : "Wi-Fi " + bars + (net.ssid.empty() ? "" : "  " + net.ssid));
}

void HomeActivity::loadProfile()
{
#ifdef __SWITCH__
    if (R_FAILED(accountInitialize(AccountServiceType_System))
        && R_FAILED(accountInitialize(AccountServiceType_Application)))
        return;

    // Ordem: usuario escolhido no seletor, ultimo aberto, pre-selecionado, primeiro da lista.
    AccountUid uid = {};
    bool found     = false;
    if (selectedUid[0] || selectedUid[1])
    {
        uid.uid[0] = selectedUid[0];
        uid.uid[1] = selectedUid[1];
        found      = true;
    }
    if (!found)
        found = R_SUCCEEDED(accountGetLastOpenedUser(&uid)) && accountUidIsValid(&uid);
    if (!found)
        found = R_SUCCEEDED(accountGetPreselectedUser(&uid)) && accountUidIsValid(&uid);
    if (!found)
    {
        AccountUid uids[8] = {};
        s32 count          = 0;
        if (R_SUCCEEDED(accountListAllUsers(uids, 8, &count)) && count > 0 && accountUidIsValid(&uids[0]))
        {
            uid   = uids[0];
            found = true;
        }
    }

    if (found)
    {
        currentUid = uid;
        // Nome e foto proprios do Switch Home vencem os da conta.
        const std::string id = profile::idOf(uid);
        remote::setCurrentUser(id);
        std::string ownName = profile::customName(id);
        if (profile::hasCustomPhoto(id))
        {
            if (FILE* file = std::fopen(profile::avatarPath(id).c_str(), "rb"))
            {
                std::fseek(file, 0, SEEK_END);
                long size = std::ftell(file);
                std::fseek(file, 0, SEEK_SET);
                if (size > 0 && (size_t)size <= profile::AVATAR_MAX_BYTES)
                {
                    avatar.resize((size_t)size);
                    if (std::fread(avatar.data(), 1, avatar.size(), file) != avatar.size())
                        avatar.clear();
                }
                std::fclose(file);
            }
        }
        AccountProfile profile;
        if (R_SUCCEEDED(accountGetProfile(&profile, uid)))
        {
            AccountProfileBase base = {};
            AccountUserData data    = {};
            if (R_SUCCEEDED(accountProfileGet(&profile, &data, &base)) && base.nickname[0] != '\0')
                profileName = base.nickname;

            u32 size = 0;
            if (avatar.empty() && R_SUCCEEDED(accountProfileGetImageSize(&profile, &size)) && size > 0 && size < 512 * 1024)
            {
                avatar.resize(size);
                u32 actual = 0;
                if (R_SUCCEEDED(accountProfileLoadImage(&profile, avatar.data(), size, &actual)))
                    avatar.resize(actual);
                else
                    avatar.clear();
            }
            accountProfileClose(&profile);
        }
        if (!ownName.empty())
            profileName = ownName;
    }
    accountExit();
#endif
}

// ---------------------------------------------------------------- aba sistema

brls::Box* HomeActivity::makeTile(const std::string& title, const std::string& subtitle,
    std::function<void()> action, brls::Label** subtitleOut)
{
    auto* tile = new brls::Box(brls::Axis::COLUMN);
    tile->setGrow(1);
    tile->setWidth(1);
    tile->setHeight(118);
    tile->setPadding(16, 18, 14, 18);
    tile->setCornerRadius(14);
    tile->setBackgroundColor(SURFACE);
    tile->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    tile->setFocusable(true);
    tile->setHighlightPadding(4);
    tile->setHighlightCornerRadius(16);
    tile->setHideHighlightBackground(true);

    // Icone em cima; titulo e subtitulo embaixo.
    std::string icon = tileIconFor(title);
    if (!icon.empty())
        tile->addView(new TileIcon(icon, title == "Reiniciar" || title == "Desligar"));
    auto* text = new brls::Box(brls::Axis::COLUMN);
    text->addView(makeLabel(tr(title), DISPLAY_BOLD, 26, INK)); // title em pt segue como chave do icone
    auto* sub = makeLabel(tr(subtitle), TEXT, 16, MUTED);
    sub->setMarginTop(3);
    text->addView(sub);
    tile->addView(text);
    if (subtitleOut)
        *subtitleOut = sub;

    tile->registerClickAction(
        [action](brls::View*)
        {
            if (action)
                action();
            return true;
        });
    // Toque no atalho faz o mesmo que o A.
    tile->addGestureRecognizer(new brls::TapGestureRecognizer(tile));
    return tile;
}

brls::Box* HomeActivity::makeStat(const std::string& label, const std::string& value)
{
    auto* stat = new brls::Box(brls::Axis::COLUMN);
    stat->setGrow(1);
    stat->setWidth(1);
    stat->addView(makeLabel(tr(label), TEXT_BOLD, 16, MUTED));
    auto* text = makeLabel(value, TEXT_BOLD, 20, INK);
    text->setMarginTop(6);
    stat->addView(text);
    return stat;
}

void HomeActivity::buildSystemTab()
{
    if (systemBuilt || !systemBox)
        return;
    systemBuilt = true;

    // Grade 6x2 de atalhos (12 blocos). Navegacao vertical por coluna.
    const int COLUMNS = 6;
    std::vector<brls::Box*> tiles;
    // Abre o Album. Com override_key_0=R no Atmosphere, segurar R abre o hbmenu.
    tiles.push_back(makeTile("Album", "R: hbmenu", [this] { openAlbum(); }));
    tiles.push_back(makeTile("Controles", "parear e ordem", [this] { openControllers(); }));
    tiles.push_back(makeTile("Usuario", profileName.empty() ? "trocar perfil" : profileName,
        [this] { openUserMenu(); }, &userValue));
    tiles.push_back(makeTile("Ajustes", "console e HOME", [this] { openSettings(); }));
    tiles.push_back(makeTile("Modulos", "segundo plano",
        [] { brls::Application::pushActivity(new BackgroundActivity()); }));
    tiles.push_back(makeTile("Desempenho", "clocks e calor", [this] { openPerformance(); }));
    tiles.push_back(makeTile("Estatisticas", "historico de jogo", [this] { openStats(); }, &statsValue));
    refreshStatsTile();
    tiles.push_back(makeTile("Navegador", "abrir um site", [this] { openBrowser(); }));
    tiles.push_back(makeTile("Mii", "criar e editar", [this] { openMii(); }));
    // Dormir, Reiniciar e Desligar num bloco so: abre o mesmo menu do botao power.
    tiles.push_back(makeTile("Energia", "sono e desligar", [this] { openPowerMenu(); }));
    tiles.push_back(makeTile("Atualizar", i18n::format(tr("versao %s"), updater::currentVersion()),
        [this] { checkUpdate(true); }, &updateValue));
    tiles.push_back(makeTile("Celular", "ajustes via QR", [this] { openPhoneLink(); }));

    for (size_t start = 0; start < tiles.size(); start += COLUMNS)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setMarginBottom(16);
        for (size_t i = start; i < start + COLUMNS && i < tiles.size(); i++)
        {
            if (i > start)
                tiles[i]->setMarginLeft(16);
            row->addView(tiles[i]);
        }
        systemBox->addView(row);
    }
    for (size_t i = 0; i < tiles.size(); i++)
    {
        if (i >= (size_t)COLUMNS)
            tiles[i]->setCustomNavigationRoute(brls::FocusDirection::UP, tiles[i - COLUMNS]);
        if (i + COLUMNS < tiles.size())
            tiles[i]->setCustomNavigationRoute(brls::FocusDirection::DOWN, tiles[i + COLUMNS]);
        else if (i < (size_t)COLUMNS && tiles.size() > (size_t)COLUMNS)
            tiles[i]->setCustomNavigationRoute(brls::FocusDirection::DOWN, tiles.back());
    }
    systemFirstRow = tiles.front();

    // Painel com dados do console.
    std::string firmware = "-", atmosphere = "-", nickname = "-", serial = "-";
    std::string sdFree = "-", nandFree = "-";
#ifdef __SWITCH__
    if (R_SUCCEEDED(setsysInitialize()))
    {
        SetSysFirmwareVersion version = {};
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&version)))
            firmware = version.display_version;
        SetSysSerialNumber number = {};
        // Atmosphere costuma mascarar o serial (XAW000...); nesse caso nao mostra.
        if (R_SUCCEEDED(setsysGetSerialNumber(&number)) && number.number[0] != '\0'
            && std::string(number.number).find("0000000000") == std::string::npos)
            serial = number.number;
        setsysExit();
    }
    if (R_SUCCEEDED(setInitialize()))
    {
        SetSysDeviceNickName nick = {};
        if (R_SUCCEEDED(setGetDeviceNickname(&nick)) && nick.nickname[0] != '\0')
            nickname = nick.nickname;
        setExit();
    }
    if (R_SUCCEEDED(splInitialize()))
    {
        u64 packed = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65000, &packed)))
        {
            char text[32];
            std::snprintf(text, sizeof text, "%u.%u.%u", (unsigned)((packed >> 56) & 0xFF),
                (unsigned)((packed >> 48) & 0xFF), (unsigned)((packed >> 40) & 0xFF));
            atmosphere = text;
        }
        splExit();
    }
    if (nsReady)
    {
        s64 free = 0, total = 0;
        if (R_SUCCEEDED(nsGetFreeSpaceSize(NcmStorageId_SdCard, &free))
            && R_SUCCEEDED(nsGetTotalSpaceSize(NcmStorageId_SdCard, &total)) && total > 0)
            sdFree = i18n::format(tr("%s de %s"), formatSize((uint64_t)free).c_str(), formatSize((uint64_t)total).c_str());
        if (R_SUCCEEDED(nsGetFreeSpaceSize(NcmStorageId_BuiltInUser, &free))
            && R_SUCCEEDED(nsGetTotalSpaceSize(NcmStorageId_BuiltInUser, &total)) && total > 0)
            nandFree = i18n::format(tr("%s de %s"), formatSize((uint64_t)free).c_str(), formatSize((uint64_t)total).c_str());
    }
#endif

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setMarginTop(6);
    panel->setPadding(18, 22, 18, 22);
    panel->setCornerRadius(14);
    panel->setBorderColor(nvgRGBAf(INK.r, INK.g, INK.b, 0.14f));
    panel->setBorderThickness(2);

    auto* line1 = new brls::Box(brls::Axis::ROW);
    line1->addView(makeStat("CONSOLE", nickname));
    line1->addView(makeStat("FIRMWARE", firmware));
    line1->addView(makeStat("ATMOSPHERE", atmosphere));
    if (serial != "-")
        line1->addView(makeStat("SERIE", serial));
    panel->addView(line1);

    auto* line2 = new brls::Box(brls::Axis::ROW);
    line2->setMarginTop(16);
    line2->addView(makeStat("LIVRE NO CARTAO SD", sdFree));
    line2->addView(makeStat("LIVRE NO CONSOLE", nandFree));
    char counts[64];
    size_t installedHomebrews = std::count_if(
        homebrews.begin(), homebrews.end(), [](const HomeGame& game) { return !game.missing && !game.store; }); // sem o atalho "INSTALAR" e a Loja
    std::snprintf(counts, sizeof counts, tr("%u jogos, %u homebrews"), (unsigned)games.size(), (unsigned)installedHomebrews);
    line2->addView(makeStat("INSTALADOS", counts));
    panel->addView(line2);

    auto* line3 = new brls::Box(brls::Axis::ROW);
    line3->setMarginTop(16);
    const char* netNames[3] = {"REDE", "SINAL", "IP"};
    for (int i = 0; i < 3; i++)
    {
        brls::Box* stat = makeStat(netNames[i], "-");
        netStatValue[i] = dynamic_cast<brls::Label*>(stat->getChildren()[1]);
        line3->addView(stat);
    }
    panel->addView(line3);
    fillNetStats();

    systemBox->addView(panel);
}

void HomeActivity::openAlbum()
{
    if (R_FAILED(sysapp::openAlbumApplet()))
        showToast("Album indisponivel agora");
}

void HomeActivity::openControllers()
{
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);
    HidLaControllerSupportResultInfo info = {};
    Result rc = hidLaShowControllerSupportForSystem(&info, &arg, false);
    if (R_FAILED(rc))
        showToast("Controles indisponiveis agora");
}

void HomeActivity::openUserSelector()
{
    PselUserSelectionSettings settings = {};
    AccountUid selected = {};
    Result rc = pselShowUserSelectorForLauncher(&selected, &settings, 0);
    if (R_FAILED(rc))
    {
        showToast("Selecao de usuario indisponivel agora");
        return;
    }

    if (accountUidIsValid(&selected))
    {
        selectedUid[0] = selected.uid[0];
        selectedUid[1] = selected.uid[1];
    }
    reloadProfile();
}

void HomeActivity::reloadProfile()
{
    profileName.clear();
    avatar.clear();
    loadProfile();
    refreshProfileView();
}

void HomeActivity::refreshProfileView()
{
    if (profileLabel)
        profileLabel->setText(profileName.empty() ? std::string(tr("Usuario")) : profileName);
    if (userValue)
        userValue->setText(profileName.empty() ? std::string(tr("trocar perfil")) : profileName);
    if (avatarImage && !avatar.empty())
    {
        avatarImage->setImageFromMem(avatar.data(), (int)avatar.size());
        avatarImage->setVisibility(brls::Visibility::VISIBLE);
        if (avatarMono)
            avatarMono->setVisibility(brls::Visibility::GONE);
    }
    else
    {
        // Usuario novo sem foto: nao deixa a foto do anterior na tela.
        if (avatarImage)
            avatarImage->setVisibility(brls::Visibility::GONE);
        if (avatarMono)
        {
            avatarMono->setText(profileName.empty() ? "?" : initials(profileName));
            avatarMono->setVisibility(brls::Visibility::VISIBLE);
            if (auto* box = dynamic_cast<brls::Box*>(avatarMono->getParent()))
                box->setBackgroundColor(colorFor(std::hash<std::string> {}(profileName)));
        }
    }
}

// Aplica a paleta nova na hora: recolore as telas abertas da paleta antiga para a nova.
// Views desenhadas a mao ja leem INK/CREAM a cada quadro. Fundo, icones e musica do pacote
// so trocam ao reabrir o HOME.
void HomeActivity::applyThemeNow(bool dark)
{
    auto from   = ui::palette();
    themeWanted = dark;
    darkTheme   = theme::apply(dark);
    auto to   = ui::palette();
    for (auto* activity : brls::Application::getActivitiesStack())
        if (activity && activity->getContentView())
            ui::recolorTree(activity->getContentView(), from, to);
    if (themeValue)
        themeValue->setText(tr(darkTheme ? "escuro" : "claro"));
    sysapp::log("tema: aplicado ao vivo (%s)", darkTheme ? "escuro" : "claro");
}

void HomeActivity::closeRunningApp()
{
    if (!sysapp::appRunning())
    {
        showToast("Nenhum jogo em segundo plano");
        return;
    }
    // Fechar pode levar ate 20 s (o jogo salva ao receber o pedido de saida): a tela
    // segue respondendo e o pump avisa quando o jogo sumiu. Durante o fechamento
    // appRunning() ja e false, entao a dica do Y e o rotulo do destaque mudam agora.
    showToast(i18n::format(tr("Fechando %s..."), runningTitle().c_str()));
    auto token = alive;
    sysapp::closeApplicationAsync(
        [this, token](bool gone)
        {
            if (!*token)
                return;
            onAppGone();
            showToast(gone ? "Software fechado" : "O jogo nao fechou");
        });
    refreshYHint();
    if (heroEyebrow && currentTab == Tab::Games)
        heroEyebrow->setText(tr("JOGO SELECIONADO"));
}

void HomeActivity::onAppGone()
{
    refreshYHint();
    // O perfil pode ter mudado no overlay do sys-clk durante o jogo: rele no proximo foco.
    perfCache.clear();
    if (heroEyebrow && currentTab == Tab::Games)
        heroEyebrow->setText(tr("JOGO SELECIONADO"));
    // O homebrew fechou: devolve o USB para a tela no PC.
    if (config::getBool("usb_view", false))
        usbview::start();
}

void HomeActivity::askCloseRunning()
{
    if (!sysapp::appRunning())
        return;
    std::string title = runningTitle();
    confirmAction(i18n::format(tr("Fechar %s?"), title.c_str()), "O progresso que nao foi salvo sera perdido.", "Fechar", true,
        [this] { closeRunningApp(); });
}

void HomeActivity::refreshYHint()
{
    bool system  = currentTab == Tab::System;
    bool closing = sysapp::appRunning() && !system;
    if (yHintLabel)
        yHintLabel->setText(tr(closing ? "Fechar jogo" : "Sistema"));
    // Faixa enxuta (no maximo 5 dicas): nas fileiras, "+ Opcoes" e "Y Sistema" saem
    // (os botoes continuam funcionando); Y volta quando fecha o jogo aberto.
    if (yHint)
        yHint->setVisibility(closing || system ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    if (plusHint)
        plusHint->setVisibility(system ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    refreshFilterBar(); // ZL ZR depende do jogo aberto (abrir e fechar passam por aqui)
}

namespace
{
// Rodando como jogo (atalho na HOME), o sistema so aceita os pedidos "RequestTo*".
// Instalado no lugar do HOME (applet de sistema), usa as sequencias "Start*".
bool runningAsApplication()
{
    AppletType type = appletGetAppletType();
    return type == AppletType_Application || type == AppletType_SystemApplication;
}
} // namespace

void HomeActivity::doSleep()
{
    Result rc = runningAsApplication() ? appletRequestToSleep() : appletStartSleepSequence(true);
    if (R_FAILED(rc))
    {
        char msg[64];
        std::snprintf(msg, sizeof msg, tr("Nao foi possivel dormir (0x%x)"), (unsigned)rc);
        showToast(msg);
    }
}

void HomeActivity::doReboot()
{
    if (runningAsApplication() && R_SUCCEEDED(appletRequestToReboot()))
        return;
    if (R_FAILED(appletStartRebootSequence()))
    {
        if (R_SUCCEEDED(spsmInitialize()))
        {
            spsmShutdown(true);
            spsmExit();
        }
        else
            showToast("Reinicio indisponivel agora");
    }
}

void HomeActivity::doShutdown()
{
    if (runningAsApplication() && R_SUCCEEDED(appletRequestToShutdown()))
        return;
    if (R_FAILED(appletStartShutdownSequence()))
    {
        if (R_SUCCEEDED(spsmInitialize()))
        {
            spsmShutdown(false);
            spsmExit();
        }
        else
            showToast("Desligamento indisponivel agora");
    }
}

void HomeActivity::confirmPower(bool reboot)
{
    confirmAction(reboot ? "Reiniciar o console?" : "Desligar o console?", "Jogos abertos serao fechados sem salvar.",
        reboot ? "Reiniciar" : "Desligar", false,
        [this, reboot]
        {
            if (reboot)
                doReboot();
            else
                doShutdown();
        });
}

void HomeActivity::confirmAction(const std::string& title, const std::string& note, const std::string& confirmText,
    bool closeParent, std::function<void()> onConfirm, const std::string& cancelText, std::function<void()> onCancel)
{
    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(640);
    panel->setPadding(34, 36, 30, 36);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    // Texto fixo traduz aqui; texto montado (com nome/versao) ja chega traduzido.
    panel->addView(makeLabel(tr(title), DISPLAY_BOLD, 44, INK));
    auto* noteLabel = makeLabel(tr(note), TEXT, 20, MUTED);
    noteLabel->setSingleLine(false);
    noteLabel->setMarginTop(8);
    panel->addView(noteLabel);

    auto* buttons = new brls::Box(brls::Axis::ROW);
    buttons->setMarginTop(28);

    auto makeButton = [](const std::string& text, NVGcolor bg, NVGcolor fg)
    {
        auto* button = new brls::Box(brls::Axis::ROW);
        button->setGrow(1);
        button->setWidth(1);
        button->setHeight(64);
        button->setCornerRadius(12);
        button->setBackgroundColor(bg);
        button->setAlignItems(brls::AlignItems::CENTER);
        button->setJustifyContent(brls::JustifyContent::CENTER);
        button->setFocusable(true);
        button->setHighlightCornerRadius(14);
        button->setHideHighlightBackground(true);
        auto* label = makeLabel(tr(text), TEXT_BOLD, 22, fg);
        label->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        button->addView(label);
        return button;
    };

    auto* cancel  = makeButton(cancelText, CREAM, INK);
    auto* confirm = makeButton(confirmText, nvgRGB(0xd9, 0x3a, 0x2b), nvgRGB(255, 255, 255));
    confirm->setMarginLeft(16);
    buttons->addView(cancel);
    buttons->addView(confirm);
    panel->addView(buttons);
    backdrop->addView(panel);

    auto close = [onCancel](brls::View*)
    {
        brls::Application::popActivity();
        if (onCancel)
            onCancel();
        return true;
    };
    cancel->registerClickAction(close);
    confirm->registerClickAction(
        [closeParent, onConfirm](brls::View*)
        {
            if (closeParent)
            {
                // Fecha o dialogo, espera a animacao e fecha o painel de baixo; so entao roda a acao.
                brls::Application::popActivity(brls::TransitionAnimation::FADE,
                    [onConfirm]
                    {
                        brls::Application::popActivity();
                        if (onConfirm)
                            onConfirm();
                    });
            }
            else
            {
                brls::Application::popActivity();
                if (onConfirm)
                    onConfirm();
            }
            return true;
        });
    backdrop->registerAction("Cancelar", brls::BUTTON_B, close);
    cancel->addGestureRecognizer(new brls::TapGestureRecognizer(cancel));
    confirm->addGestureRecognizer(new brls::TapGestureRecognizer(confirm));

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(cancel);
}

namespace
{
// Linha de menu cujo foco e o fundo pintado (SURFACE), sem o anel do borealis.
class FocusFillRow : public brls::Box
{
  public:
    FocusFillRow()
        : brls::Box(brls::Axis::ROW)
    {
    }

    void onFocusGained() override
    {
        brls::Box::onFocusGained();
        setBackgroundColor(SURFACE);
    }

    void onFocusLost() override
    {
        brls::Box::onFocusLost();
        setBackgroundColor(nvgRGBA(0, 0, 0, 0));
    }
};
} // namespace

void HomeActivity::openPowerMenu()
{
    if (powerMenuOpen) // segurar de novo com o menu aberto nao empilha outro
        return;
    powerMenuOpen = true;

    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    // Cartao opaco no creme, linhas de 64 px sem fundo: o foco pinta a linha (SURFACE) e o
    // vermelho do Desligar fica so numa barra lateral, sem um bloco vermelho no meio do menu.
    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(520);
    panel->setPadding(30, 32, 26, 32);
    panel->setCornerRadius(24);
    panel->setBackgroundColor(CREAM);
    panel->addView(makeLabel(tr("Opcoes de energia"), DISPLAY_BOLD, 40, INK));

    auto makeButton = [](const std::string& text, const std::string& hint, bool danger)
    {
        auto* button = new FocusFillRow();
        button->setHeight(64);
        button->setMarginTop(10);
        button->setCornerRadius(10);
        button->setAlignItems(brls::AlignItems::STRETCH);
        button->setFocusable(true);
        button->setHideHighlight(true);
        auto* bar = new brls::Box(brls::Axis::ROW);
        bar->setWidth(5);
        bar->setCornerRadius(2);
        bar->setMarginTop(10);
        bar->setMarginBottom(10);
        bar->setBackgroundColor(danger ? nvgRGB(0xc2, 0x41, 0x2f) : nvgRGBA(0, 0, 0, 0));
        button->addView(bar);
        auto* texts = new brls::Box(brls::Axis::COLUMN);
        texts->setJustifyContent(brls::JustifyContent::CENTER);
        texts->setPadding(0, 20, 0, 15);
        texts->addView(makeLabel(tr(text), TEXT_BOLD, 24, INK));
        texts->addView(makeLabel(tr(hint), TEXT, 16, MUTED));
        button->addView(texts);
        return button;
    };

    auto* sleep    = makeButton("Descansar", "Modo de descanso", false);
    auto* shutdown = makeButton("Desligar", "Jogos abertos sao fechados sem salvar", true);
    auto* reboot   = makeButton("Reiniciar", "Jogos abertos sao fechados sem salvar", false);
    sleep->setMarginTop(18);
    panel->addView(sleep);
    panel->addView(shutdown);
    panel->addView(reboot);
    backdrop->addView(panel);

    // Fecha o menu e so entao roda a acao (o descanso precisa da HOME limpa ao acordar).
    auto choose = [this](std::function<void()> action)
    {
        return [this, action](brls::View*)
        {
            powerMenuOpen = false;
            brls::Application::popActivity(brls::TransitionAnimation::NONE, action);
            return true;
        };
    };
    sleep->registerClickAction(choose([this] { doSleep(); }));
    shutdown->registerClickAction(choose([this] { doShutdown(); }));
    reboot->registerClickAction(choose([this] { doReboot(); }));
    backdrop->registerAction("Cancelar", brls::BUTTON_B,
        [this](brls::View*)
        {
            powerMenuOpen = false;
            brls::Application::popActivity();
            return true;
        });
    for (auto* button : { sleep, shutdown, reboot })
        button->addGestureRecognizer(new brls::TapGestureRecognizer(button));

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(sleep);
}

// ------------------------------------------------------------- painel opcoes (+)

namespace
{
// View vazia que marca quando a secao do painel e destruida (troca de secao ou painel
// fechado): callbacks atrasados conferem a marca antes de mexer nos labels.
class AliveMarker : public brls::View
{
  public:
    explicit AliveMarker(std::shared_ptr<bool> flag)
        : flag(std::move(flag))
    {
        setDimensions(0, 0);
    }
    ~AliveMarker() override { *flag = false; }
    void draw(NVGcontext*, float, float, float, float, brls::Style, brls::FrameContext*) override { }

  private:
    std::shared_ptr<bool> flag;
};
} // namespace

void HomeActivity::openOptions(size_t index, Tab tab)
{
    const auto& list = tab == Tab::Games ? games : homebrews;
    if (index >= list.size())
        return;
    if (list[index].missing) // atalho sem o app no cartao: nao ha o que mostrar, so instalar
    {
        askInstallEquinox();
        return;
    }
    if (list[index].store) // a Loja nao tem opcoes de app: abre ela
    {
        openStore("");
        return;
    }
    ensureSize(list[index]);
    const HomeGame game = list[index]; // copia: a lista pode ser recarregada depois
    const bool isGame   = game.nroPath.empty();

    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(1040);
    panel->setHeight(640);
    panel->setPadding(30, 40, 20, 40);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);

    // Cabecalho: icone, nome, versao e editora.
    auto* header = new brls::Box(brls::Axis::ROW);
    header->setAlignItems(brls::AlignItems::CENTER);
    header->setShrink(0);
    auto* icon = new brls::Box(brls::Axis::ROW);
    icon->setDimensions(96, 96);
    icon->setShrink(0);
    icon->setCornerRadius(10);
    icon->setClipsToBounds(true);
    icon->setBackgroundColor(game.color);
    icon->setAlignItems(brls::AlignItems::CENTER);
    icon->setJustifyContent(brls::JustifyContent::CENTER);
    if (!game.texture)
        icon->addView(makeLabel(game.monogram, DISPLAY, 34, nvgRGBA(255, 255, 255, 220)));
    else
    {
        auto* img = new TextureView(game.texture, 10);
        img->setDimensions(96, 96);
        icon->addView(img);
    }
    header->addView(icon);

    auto* titles = new brls::Box(brls::Axis::COLUMN);
    titles->setMarginLeft(24);
    titles->setGrow(1);
    titles->setWidth(1);
    titles->addView(makeLabel(game.title, DISPLAY_BOLD, 40, INK));
    std::string sub;
    if (!game.version.empty())
        sub = i18n::format(tr("Versao %s"), game.version.c_str());
    if (!game.studio.empty())
        sub += (sub.empty() ? "" : "   |   ") + game.studio;
    auto* subLabel = makeLabel(sub, TEXT, 19, MUTED);
    subLabel->setMarginTop(4);
    titles->addView(subLabel);
    header->addView(titles);
    panel->addView(header);

    auto makeDivider = []()
    {
        auto* line = new brls::Box(brls::Axis::ROW);
        line->setHeight(2);
        line->setShrink(0);
        line->setBackgroundColor(BAND);
        return line;
    };
    auto* topLine = makeDivider();
    topLine->setMargins(20, 0, 18, 0);
    panel->addView(topLine);

    // Corpo: menu a esquerda, conteudo a direita.
    auto* body = new brls::Box(brls::Axis::ROW);
    body->setGrow(1);
    auto* menu = new brls::Box(brls::Axis::COLUMN);
    menu->setWidth(300);
    menu->setShrink(0);
    menu->setMarginRight(30);
    auto* detail = new brls::Box(brls::Axis::COLUMN);
    detail->setGrow(1);
    detail->setWidth(1);
    body->addView(menu);
    body->addView(detail);
    panel->addView(body);

    auto* bottomLine = makeDivider();
    bottomLine->setMarginTop(12);
    panel->addView(bottomLine);
    auto* footer = new brls::Box(brls::Axis::ROW);
    footer->setShrink(0);
    footer->setHeight(56);
    footer->setAlignItems(brls::AlignItems::CENTER);
    footer->setJustifyContent(brls::JustifyContent::FLEX_END);
    auto* backHint = makeHint("B", "Voltar");
    footer->addView(backHint);
    auto* okHint = makeHint("A", "OK");
    okHint->setMarginRight(0);
    footer->addView(okHint);
    panel->addView(footer);
    backdrop->addView(panel);

    // ---- secao Informacoes
    auto showInfo = [this, detail, game, isGame]()
    {
        detail->clearViews(true);
        std::vector<std::pair<std::string, std::string>> fields;
        if (isGame)
        {
            fields.push_back({ "EDITORA", game.studio });
            fields.push_back({ "VERSAO", game.version });
            fields.push_back({ "TAMANHO", game.sizeBytes ? formatSize(game.sizeBytes) : "" });
            fields.push_back({ "TEMPO DE JOGO", game.playMinutes ? formatPlaytime(game.playMinutes) : "" });
            fields.push_back({ "ULTIMA VEZ", game.lastPlayed ? formatDate(game.lastPlayed) : "" });
            fields.push_back({ "VEZES INICIADO", game.launches ? std::to_string(game.launches) : "" });
            char id[24];
            std::snprintf(id, sizeof id, "%016lX", (unsigned long)game.programId);
            fields.push_back({ "ID DO SOFTWARE", id });
        }
        else if (!game.shortcutId.empty())
        {
            std::string path = game.target;
            if (path.rfind("sdmc:", 0) == 0)
                path = path.substr(5);
            fields.push_back({ "TIPO", tr(game.site ? "Site" : "Homebrew com argumentos") });
            fields.push_back({ "GUARDADO EM", "shortcuts.ini [" + game.shortcutId + "]" });
            if (game.site)
                fields.push_back({ "ENDERECO", game.target });
            else
            {
                fields.push_back({ "ARQUIVO", path });
                fields.push_back({ "ARGUMENTOS", game.args.empty() ? std::string(tr("Nenhum")) : game.args });
            }
        }
        else
        {
            uint64_t size = game.sizeBytes;
            struct stat info;
            if (!size && stat(game.nroPath.c_str(), &info) == 0)
                size = (uint64_t)info.st_size;
            std::string path = game.nroPath;
            if (path.rfind("sdmc:", 0) == 0)
                path = path.substr(5);
            fields.push_back({ "AUTOR", game.studio });
            fields.push_back({ "VERSAO", game.version });
            fields.push_back({ "TAMANHO", size ? formatSize(size) : "" });
            fields.push_back({ "ARQUIVO", path });
        }

        brls::Box* row = nullptr;
        int inRow      = 0;
        for (const auto& field : fields)
        {
            if (field.second.empty())
                continue;
            bool wide = field.first == "ARQUIVO" || field.first == "ENDERECO" || field.first == "ARGUMENTOS";
            if (!row || inRow == 2 || wide)
            {
                row = new brls::Box(brls::Axis::ROW);
                row->setMarginBottom(22);
                detail->addView(row);
                inRow = 0;
            }
            auto* cell = new brls::Box(brls::Axis::COLUMN);
            cell->setGrow(1);
            cell->setWidth(1);
            cell->addView(makeLabel(tr(field.first), TEXT_BOLD, 16, MUTED)); // field.first fica em pt (comparado acima)
            auto* value = makeLabel(field.second, TEXT_BOLD, 24, INK);
            value->setMarginTop(6);
            cell->addView(value);
            row->addView(cell);
            inRow = wide ? 2 : inRow + 1;
        }
    };

    // ---- secao Gerenciar software
    auto showManage = [this, detail, game, isGame]()
    {
        detail->clearViews(true);
        auto addAction = [this, detail](const std::string& title, const std::string& desc, bool danger,
                             std::function<void()> action)
        {
            auto* row = new brls::Box(brls::Axis::COLUMN);
            row->setPadding(16, 20, 16, 20);
            row->setMarginBottom(12);
            row->setCornerRadius(12);
            row->setBackgroundColor(CREAM);
            row->setFocusable(true);
            row->setHighlightCornerRadius(14);
            row->setHideHighlightBackground(true);
            row->addView(makeLabel(tr(title), TEXT_BOLD, 23, danger ? nvgRGB(0xd9, 0x3a, 0x2b) : INK));
            auto* text = makeLabel(tr(desc), TEXT, 17, MUTED);
            text->setSingleLine(false);
            text->setMarginTop(6);
            row->addView(text);
            row->registerClickAction(
                [action](brls::View*)
                {
                    action();
                    return true;
                });
            row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
            detail->addView(row);
        };

        if (isGame)
        {
            uint64_t id       = game.programId;
            std::string title = game.title;
            if (id == sysapp::runningProgramId())
                addAction("Fechar o software", "Encerra o jogo em segundo plano. O que nao foi salvo sera perdido.",
                    true,
                    [this, title]
                    {
                        confirmAction(i18n::format(tr("Fechar %s?"), title.c_str()),
                            "O progresso que nao foi salvo sera perdido.", "Fechar", true, [this] { closeRunningApp(); });
                    });
            addAction("Verificar dados corrompidos", "Confere se os arquivos do software estao integros. Nada e apagado.",
                false,
                [this, id, title]
                {
                    brls::Application::popActivity();
                    startVerify(id, title);
                });
            addAction("Arquivar o software",
                "Libera espaco apagando o software. Os dados salvos e o icone ficam; para jogar de novo e preciso reinstalar.",
                true,
                [this, id, title]
                {
                    confirmAction(i18n::format(tr("Arquivar %s?"), title.c_str()),
                        "O software sera apagado para liberar espaco. Os dados salvos continuam no console.", "Arquivar",
                        true, [this, id, title] { removeGame(id, title, false); });
                });
            addAction("Apagar o software",
                "Remove o software e o icone do menu. Os dados salvos nao sao apagados.", true,
                [this, id, title]
                {
                    confirmAction(i18n::format(tr("Apagar %s?"), title.c_str()),
                        "O software e o icone serao removidos. Os dados salvos continuam no console.", "Apagar", true,
                        [this, id, title] { removeGame(id, title, true); });
                });
        }
        else if (!game.shortcutId.empty())
        {
            HomeGame item = game;
            addAction("Apagar atalho",
                game.site ? "Tira o atalho da fileira. O site nao e afetado."
                          : "Tira o atalho da fileira. O homebrew continua no cartao.",
                true,
                [this, item]
                {
                    confirmAction(i18n::format(tr("Apagar o atalho %s?"), item.title.c_str()), "Ele sai da fileira e do shortcuts.ini.",
                        "Apagar", true, [this, item] { deleteShortcut(item); });
                });
        }
        else
        {
            std::string path  = game.nroPath;
            std::string title = game.title;
            if (game.storeUpdate && !game.storePackage.empty())
            {
                std::string package = game.storePackage;
                addAction("Atualizar pela loja",
                    i18n::format(tr("A versao %s esta na Homebrew App Store. Abre a loja nos detalhes do app."),
                        game.storeVersion.c_str()),
                    false, [this, package] { closeOverlays([this, package] { openStore(package); }); });
            }
            addAction("Apagar o homebrew", "Apaga o arquivo .nro do cartao SD. Outros arquivos da pasta continuam.", true,
                [this, path, title]
                {
                    confirmAction(i18n::format(tr("Apagar %s?"), title.c_str()), "O arquivo .nro sera apagado do cartao SD.", "Apagar", true,
                        [this, path, title] { removeHomebrew(path, title); });
                });
        }
    };

    auto addMenuItem = [menu, detail](const std::string& text, std::function<void()> show)
    {
        auto* item = new brls::Box(brls::Axis::ROW);
        item->setPadding(14, 18, 14, 18);
        item->setMarginBottom(6);
        item->setCornerRadius(10);
        item->setFocusable(true);
        item->setHighlightCornerRadius(12);
        item->setHideHighlightBackground(true);
        item->addView(makeLabel(tr(text), TEXT_BOLD, 22, INK));
        item->getFocusEvent()->subscribe([show](brls::View*) { show(); });
        // A entra no conteudo da direita (se houver algo focavel la).
        item->registerClickAction(
            [detail](brls::View*)
            {
                brls::View* target = detail->getDefaultFocus();
                if (target)
                    brls::Application::giveFocus(target);
                return true;
            });
        item->addGestureRecognizer(new brls::TapGestureRecognizer(item, [] {}));
        menu->addView(item);
        return item;
    };

    // ---- secao Organizar: pasta e posicao na fileira
    auto showOrganize = [this, detail, game, tab]()
    {
        detail->clearViews(true);
        auto addAction = [detail](const std::string& title, const std::string& desc, std::function<void()> action)
        {
            auto* row = new brls::Box(brls::Axis::COLUMN);
            row->setPadding(16, 20, 16, 20);
            row->setMarginBottom(12);
            row->setCornerRadius(12);
            row->setBackgroundColor(CREAM);
            row->setFocusable(true);
            row->setHighlightCornerRadius(14);
            row->setHideHighlightBackground(true);
            row->addView(makeLabel(tr(title), TEXT_BOLD, 23, INK));
            auto* text = makeLabel(tr(desc), TEXT, 17, MUTED);
            text->setSingleLine(false);
            text->setMarginTop(6);
            row->addView(text);
            row->registerClickAction(
                [action](brls::View*)
                {
                    action();
                    return true;
                });
            row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
            detail->addView(row);
        };
        std::string key    = keyFor(game);
        std::string folder = folderOf(tab, key);
        bool favorite      = isFavorite(tab, game);
        uint64_t favId     = game.programId;
        std::string favNro = game.nroPath;
        addAction(favorite ? "Tirar dos favoritos" : "Favoritar",
            favorite ? "A estrela some da capa." : "Poe uma estrela na capa. X > So favoritos mostra so estes.",
            [this, key, tab, favorite, favId, favNro]
            {
                closeOverlays(
                    [this, key, tab, favorite, favId, favNro]
                    {
                        setFavorite(tab, key, !favorite);
                        // applyFilterNow tambem limpa o destaque se a fileira ficou vazia
                        // (ultimo favorito tirado com "So favoritos").
                        applyFilterNow(tab);
                        focusEntry(tab, favId, favNro);
                        showToast(favorite ? "Tirado dos favoritos" : "Adicionado aos favoritos");
                    });
            });
        addAction(folder.empty() ? "Colocar em uma pasta" : "Trocar de pasta",
            "Agrupa jogos ou homebrews em um so cartao na fileira.",
            [this, key, tab]
            {
                closeOverlays(
                    [this, key, tab]
                    {
                        auto& list = listFor(tab);
                        for (size_t i = 0; i < list.size(); i++)
                            if (keyFor(list[i]) == key)
                                chooseFolder(i, tab);
                    });
            });
        if (!folder.empty())
            addAction(i18n::format(tr("Tirar da pasta %s"), folder.c_str()), "Volta a aparecer sozinho na fileira.",
                [this, key, tab]
                {
                    // Fecha o painel e a pasta aberta antes de refazer a fileira.
                    closeOverlays(
                        [this, key, tab]
                        {
                            setFolder(tab, key, "");
                            rebuildRow(tab);
                            focusItem(tab, 0);
                        });
                });
        addAction("Mover para o inicio", "Coloca na primeira posicao. Na fileira, ZL e ZR movem um passo.",
            [this, key, tab]
            {
                closeOverlays([this, key, tab] {
                auto& list = listFor(tab);
                for (size_t i = 0; i < list.size(); i++)
                    if (keyFor(list[i]) == key)
                    {
                        HomeGame item = std::move(list[i]);
                        list.erase(list.begin() + (long)i);
                        // Atalhos fixos (Loja, Equinox) continuam na frente: o item vai logo depois.
                        list.insert(list.begin() + (long)pinnedCount(list), std::move(item));
                        break;
                    }
                saveOrder(tab);
                rebuildRow(tab);
                focusItem(tab, pinnedCount(list));
                });
            });
    };

    // ---- secao Conquistas (Greeny, opcional): so le os arquivos do Greeny.
    auto showAchievements = [this, detail, game]()
    {
        detail->clearViews(true);
        greeny::Summary sum = greeny::summary(game.programId);
        auto items          = greeny::list(game.programId);

        auto* head = new brls::Box(brls::Axis::ROW);
        head->setShrink(0);
        head->setAlignItems(brls::AlignItems::FLEX_END);
        head->setMarginBottom(14);
        auto* headTrophy = new TrophyIcon(40, sum.unlocked >= sum.total ? TrophyIcon::Platinum : TrophyIcon::Gold);
        headTrophy->setMarginRight(12);
        headTrophy->setMarginBottom(4);
        head->addView(headTrophy);
        auto* count = makeLabel(std::to_string(sum.unlocked) + "/" + std::to_string(sum.total), DISPLAY_BOLD, 40, INK);
        head->addView(count);
        auto* pts = makeLabel(i18n::format(tr("%d de %d pontos"), (int)sum.points, (int)sum.totalPoints),
            TEXT_BOLD, 19, MUTED);
        pts->setMarginLeft(16);
        pts->setMarginBottom(6);
        head->addView(pts);
        detail->addView(head);

        auto* scroll = new brls::ScrollingFrame();
        scroll->setGrow(1);
        auto* listBox = new brls::Box(brls::Axis::COLUMN);
        listBox->setPadding(4, 6, 10, 6);

        auto addRowBox = [listBox](std::function<void()> action)
        {
            auto* row = new brls::Box(brls::Axis::ROW);
            row->setPadding(12, 18, 12, 18);
            row->setMarginBottom(8);
            row->setCornerRadius(12);
            row->setBackgroundColor(CREAM);
            row->setAlignItems(brls::AlignItems::CENTER);
            row->setFocusable(true);
            row->setHighlightCornerRadius(14);
            row->setHideHighlightBackground(true);
            if (action)
            {
                row->registerClickAction(
                    [action](brls::View*)
                    {
                        action();
                        return true;
                    });
                row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
            }
            listBox->addView(row);
            return row;
        };

        if (greeny::installed())
        {
            auto* open = addRowBox(
                [this]
                {
                    closeOverlays(
                        [this]
                        {
                            HomeGame app;
                            app.title   = "Greeny";
                            app.nroPath = greeny::APP_PATH;
                            openHomebrew(app);
                        });
                });
            open->addView(makeLabel(tr("Abrir o Greeny"), TEXT_BOLD, 21, INK));
            auto* note = makeLabel(tr("perfil, rankings e amigos"), TEXT, 17, MUTED);
            note->setMarginLeft(14);
            open->addView(note);
        }

        for (const auto& item : items)
        {
            auto* row = addRowBox(nullptr);
            row->addView(new TrophyIcon(28, TrophyIcon::fromTier(item.tier), !item.unlocked));

            auto* texts = new brls::Box(brls::Axis::COLUMN);
            texts->setGrow(1);
            texts->setWidth(1);
            texts->setMarginLeft(16);
            texts->setMarginRight(12);
            texts->addView(makeLabel(item.name, TEXT_BOLD, 20, item.unlocked ? INK : MUTED));
            if (!item.desc.empty())
            {
                auto* desc = makeLabel(item.desc, TEXT, 16, MUTED);
                desc->setSingleLine(false);
                desc->setMarginTop(4);
                texts->addView(desc);
            }
            row->addView(texts);

            std::string status;
            if (item.unlocked)
                status = item.unlockedAt ? formatDate(item.unlockedAt) : std::string(tr("Desbloqueada"));
            else if (item.hasProgress)
                status = i18n::format(tr("Progresso %lld"), (long long)item.progress);
            auto* right = new brls::Box(brls::Axis::COLUMN);
            right->setShrink(0);
            right->setAlignItems(brls::AlignItems::FLEX_END);
            auto* points = makeLabel(std::to_string(item.points) + " pts", TEXT_BOLD, 18, item.unlocked ? INK : MUTED);
            points->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
            right->addView(points);
            if (!status.empty())
            {
                auto* when = makeLabel(status, TEXT, 16, MUTED);
                when->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
                when->setMarginTop(3);
                right->addView(when);
            }
            row->addView(right);
        }

        scroll->setContentView(listBox);
        detail->addView(scroll);

        auto* credit = makeLabel(std::string(greeny::CREDIT) + "  \xC2\xB7  " + greeny::CREDIT_URL, TEXT_BOLD, 16, MUTED);
        credit->setMarginTop(8);
        detail->addView(credit);
    };

    // ---- secao Desempenho: perfil do sys-clk salvo para o jogo (vale mesmo com ele fechado).
    auto showPerformance = [this, detail, game]()
    {
        detail->clearViews(true);
        uint64_t id       = game.programId;
        std::string title = game.title;

        sysclk::TitleProfiles profiles {};
        bool ok = perfprofile::read(id, profiles);
        perfCache.erase(id);
        if (ok)
            perfCache.emplace(id, profiles);

        auto* note = makeLabel(tr(ok ? "Salvo no sys-clk para este jogo. Vale toda vez que ele abrir, mesmo depois de "
                                       "reiniciar o console."
                                     : "O sys-clk nao esta ligado. Ligue em Sistema > Modulos para salvar um perfil."),
            TEXT, 17, MUTED);
        note->setSingleLine(false);
        detail->addView(note);
        if (!ok)
            return;

        struct Labels
        {
            std::shared_ptr<bool> alive = std::make_shared<bool>(true);
            brls::Label* name[3]        = {};
            brls::Label* values[3]      = {};
        };
        auto labels = std::make_shared<Labels>();
        detail->addView(new AliveMarker(labels->alive));

        const char* MODE_KEYS[3] = { "PORTATIL", "CARREGANDO", "NA BASE" };
        auto* modes              = new brls::Box(brls::Axis::ROW);
        modes->setMarginTop(14);
        modes->setShrink(0);
        for (int m = 0; m < 3; m++)
        {
            auto* box = new brls::Box(brls::Axis::COLUMN);
            box->setGrow(1);
            box->setWidth(1);
            box->setPadding(14, 16, 14, 16);
            box->setCornerRadius(12);
            box->setBackgroundColor(CREAM);
            if (m)
                box->setMarginLeft(12);
            box->addView(makeLabel(tr(MODE_KEYS[m]), TEXT_BOLD, 15, MUTED));
            labels->name[m] = makeLabel("", TEXT_BOLD, 22, INK);
            labels->name[m]->setMarginTop(4);
            box->addView(labels->name[m]);
            labels->values[m] = makeLabel("", TEXT, 15, MUTED);
            labels->values[m]->setSingleLine(false);
            labels->values[m]->setMarginTop(6);
            box->addView(labels->values[m]);
            modes->addView(box);
        }
        detail->addView(modes);

        auto fill = [labels](const sysclk::TitleProfiles& current)
        {
            for (int m = 0; m < 3; m++)
            {
                bool set = perfprofile::modeSet(current, m);
                labels->name[m]->setText(perfprofile::presetName(current, m));
                labels->name[m]->setTextColor(set ? INK : MUTED);
                labels->values[m]->setText(perfprofile::values(current, m));
            }
        };
        fill(profiles);
        // Rele o sys-clk (volta da tela Desempenho ou depois de zerar) e atualiza o resumo.
        auto refresh = [this, id, labels, fill]()
        {
            if (!*labels->alive)
                return;
            sysclk::TitleProfiles current {};
            perfCache.erase(id);
            if (!perfprofile::read(id, current))
                return;
            perfCache.emplace(id, current);
            fill(current);
        };

        auto addAction = [detail](const std::string& text, const std::string& desc, bool danger,
                             std::function<void()> action)
        {
            auto* row = new brls::Box(brls::Axis::COLUMN);
            row->setPadding(14, 20, 14, 20);
            row->setMarginTop(12);
            row->setCornerRadius(12);
            row->setBackgroundColor(CREAM);
            row->setFocusable(true);
            row->setHighlightCornerRadius(14);
            row->setHideHighlightBackground(true);
            row->addView(makeLabel(tr(text), TEXT_BOLD, 22, danger ? nvgRGB(0xd9, 0x3a, 0x2b) : INK));
            auto* sub = makeLabel(tr(desc), TEXT, 16, MUTED);
            sub->setMarginTop(4);
            row->addView(sub);
            row->registerClickAction(
                [action](brls::View*)
                {
                    action();
                    return true;
                });
            row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
            detail->addView(row);
            return row;
        };
        auto* edit = addAction("Editar perfil", "Abre a tela Desempenho para este jogo.", false,
            [id, title] { brls::Application::pushActivity(new PerformanceActivity(id, title, true)); });
        // O foco volta para esta linha ao sair da tela Desempenho: atualiza o resumo.
        edit->getFocusEvent()->subscribe([refresh](brls::View*) { refresh(); });
        addAction("Voltar tudo ao padrao do jogo", "Apaga o perfil dos 3 modos.", true,
            [this, id, title, refresh]
            {
                confirmAction("Voltar ao padrao?",
                    i18n::format(tr("O perfil de desempenho de %s sera apagado nos 3 modos."), title.c_str()),
                    "Apagar perfil", false,
                    [this, id, refresh]
                    {
                        if (!perfprofile::clear(id))
                            showToast("O sys-clk recusou a mudanca");
                        refresh();
                    });
            });
    };

    // ---- secao Atalhos: cria um atalho deste homebrew com argumentos, ou de um site.
    auto showShortcuts = [this, detail, game]()
    {
        detail->clearViews(true);
        struct Form
        {
            bool site       = false;
            bool nameEdited = false; // sem editar, o nome segue o tipo (homebrew: o nome dele)
            std::string homebrewName;
            std::string name, args, url = "https://";
            brls::Box* segment[2]      = {};
            brls::Label* segmentText[2] = {};
            brls::Label* fieldTitle    = nullptr;
            brls::Label* fieldValue    = nullptr;
            brls::Label* nameValue     = nullptr;
        };
        auto form          = std::make_shared<Form>();
        form->homebrewName = game.title;
        form->name         = game.title;

        auto note = makeLabel(tr("O atalho aparece na fileira de homebrews e pode ir para pastas e favoritos. "
                                 "Fica em /switch/switch-home/shortcuts.ini."),
            TEXT, 17, MUTED);
        note->setSingleLine(false);
        note->setMarginBottom(16);
        detail->addView(note);

        // Mostra o valor digitado, ou um convite em cinza quando vazio.
        auto showValue = [](brls::Label* label, const std::string& value, const std::string& empty)
        {
            label->setText(value.empty() ? std::string(tr(empty)) : value);
            label->setTextColor(value.empty() ? MUTED : INK);
        };
        auto refresh = [form, showValue]()
        {
            for (int i = 0; i < 2; i++)
            {
                bool on = (i == 1) == form->site;
                form->segment[i]->setBackgroundColor(on ? INK : CREAM);
                form->segmentText[i]->setTextColor(on ? SURFACE : INK);
            }
            form->fieldTitle->setText(tr(form->site ? "ENDERECO" : "ARGUMENTOS"));
            if (form->site)
                showValue(form->fieldValue, form->url == "https://" ? "" : form->url, "Aperte A para digitar o endereco");
            else
                showValue(form->fieldValue, form->args, "Aperte A para digitar (ex.: --opcao valor)");
            showValue(form->nameValue, form->name, "Aperte A para dar um nome");
        };

        auto makeRow = [](brls::Box* row, std::function<void()> action)
        {
            row->setCornerRadius(12);
            row->setFocusable(true);
            row->setHighlightCornerRadius(14);
            row->setHideHighlightBackground(true);
            row->registerClickAction(
                [action](brls::View*)
                {
                    action();
                    return true;
                });
            row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
        };

        // Tipo: dois botoes lado a lado.
        auto* segments = new brls::Box(brls::Axis::ROW);
        segments->setShrink(0);
        segments->setMarginBottom(14);
        const char* names[2] = { "Este homebrew com argumentos", "Site" };
        for (int i = 0; i < 2; i++)
        {
            auto* button = new brls::Box(brls::Axis::ROW);
            button->setGrow(i == 0 ? 1.6f : 1.0f);
            button->setWidth(1);
            button->setHeight(56);
            button->setAlignItems(brls::AlignItems::CENTER);
            button->setJustifyContent(brls::JustifyContent::CENTER);
            if (i)
                button->setMarginLeft(12);
            auto* text = makeLabel(tr(names[i]), TEXT_BOLD, 19, INK);
            text->setHorizontalAlign(brls::HorizontalAlign::CENTER);
            button->addView(text);
            bool site = i == 1;
            makeRow(button,
                [form, refresh, site]
                {
                    form->site = site;
                    if (!form->nameEdited)
                        form->name = site ? "" : form->homebrewName;
                    refresh();
                });
            form->segment[i]     = button;
            form->segmentText[i] = text;
            segments->addView(button);
        }
        detail->addView(segments);

        auto makeField = [detail, makeRow](const std::string& title, brls::Label*& titleOut, brls::Label*& valueOut,
                             std::function<void()> action)
        {
            auto* row = new brls::Box(brls::Axis::COLUMN);
            row->setPadding(12, 20, 12, 20);
            row->setMarginBottom(12);
            row->setBackgroundColor(CREAM);
            titleOut = makeLabel(tr(title), TEXT_BOLD, 15, MUTED);
            row->addView(titleOut);
            valueOut = makeLabel("", TEXT_BOLD, 22, INK);
            valueOut->setMarginTop(4);
            row->addView(valueOut);
            makeRow(row, action);
            detail->addView(row);
        };
        brls::Label* nameTitle = nullptr;
        makeField("NOME", nameTitle, form->nameValue,
            [form, refresh]
            {
                std::string text;
                if (askText(tr("Nome do atalho"), form->name, 64, text))
                {
                    form->name       = text;
                    form->nameEdited = !text.empty();
                    refresh();
                }
            });
        makeField("ARGUMENTOS", form->fieldTitle, form->fieldValue,
            [form, refresh]
            {
                std::string text;
                if (form->site ? askText(tr("Endereco do site"), form->url, 500, text)
                               : askText(tr("Argumentos"), form->args, 400, text))
                {
                    (form->site ? form->url : form->args) = text;
                    refresh();
                }
            });

        std::string nro = game.nroPath;
        auto* create    = new brls::Box(brls::Axis::ROW);
        create->setHeight(60);
        create->setMarginTop(4);
        create->setBackgroundColor(INK);
        create->setAlignItems(brls::AlignItems::CENTER);
        create->setJustifyContent(brls::JustifyContent::CENTER);
        auto* createText = makeLabel(tr("Criar atalho"), TEXT_BOLD, 21, SURFACE);
        createText->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        create->addView(createText);
        makeRow(create,
            [this, form, nro]
            {
                shortcuts::Shortcut s;
                s.name = form->name;
                if (form->site)
                {
                    s.kind   = shortcuts::Kind::Site;
                    s.target = shortcuts::normalizeUrl(form->url);
                    if (s.target.empty())
                    {
                        showToast("Digite um endereco de site valido");
                        return;
                    }
                    if (s.name.empty()) // sem nome: usa o dominio
                    {
                        size_t start = s.target.find("://") + 3;
                        s.name       = s.target.substr(start, s.target.find('/', start) - start);
                    }
                }
                else
                {
                    s.kind   = shortcuts::Kind::Homebrew;
                    s.target = nro;
                    s.args   = form->args;
                }
                if (s.name.empty())
                {
                    showToast("Digite um nome para o atalho");
                    return;
                }
                addShortcut(s);
            });
        detail->addView(create);
        refresh();
    };

    auto* first = addMenuItem("Informacoes do software", showInfo);
    if (isGame && greeny::summary(game.programId).any())
        addMenuItem("Conquistas", showAchievements);
    addMenuItem(isGame                     ? "Gerenciar software"
            : !game.shortcutId.empty() ? "Gerenciar atalho"
                                       : "Gerenciar homebrew",
        showManage);
    if (!isGame && game.shortcutId.empty() && !game.missing)
        addMenuItem("Atalhos", showShortcuts);
    if (isGame && game.programId)
        addMenuItem("Desempenho", showPerformance);
    if (!game.pinned) // atalho fixo: sem pasta e sem mudar de lugar
        addMenuItem("Organizar", showOrganize);
    showInfo();

    backdrop->registerAction("Voltar", brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(first);
}

// ------------------------------------------------------------- filtros e favoritos

namespace
{
// Minusculas sem acento (so latim basico em UTF-8): "Pokémon" acha com "pokemon".
std::string foldText(const std::string& text)
{
    // Segundo byte de U+00C0..U+00FF (o primeiro e 0xC3) e a letra sem acento.
    struct Accent
    {
        unsigned char second;
        char plain;
    };
    static const Accent accents[] = {
        { 0xA0, 'a' }, { 0xA1, 'a' }, { 0xA2, 'a' }, { 0xA3, 'a' }, { 0xA4, 'a' }, { 0xA7, 'c' },
        { 0xA8, 'e' }, { 0xA9, 'e' }, { 0xAA, 'e' }, { 0xAB, 'e' }, { 0xAC, 'i' }, { 0xAD, 'i' },
        { 0xAE, 'i' }, { 0xAF, 'i' }, { 0xB1, 'n' }, { 0xB2, 'o' }, { 0xB3, 'o' }, { 0xB4, 'o' },
        { 0xB5, 'o' }, { 0xB6, 'o' }, { 0xB9, 'u' }, { 0xBA, 'u' }, { 0xBB, 'u' }, { 0xBC, 'u' },
        { 0x80, 'a' }, { 0x81, 'a' }, { 0x82, 'a' }, { 0x83, 'a' }, { 0x84, 'a' }, { 0x87, 'c' },
        { 0x88, 'e' }, { 0x89, 'e' }, { 0x8A, 'e' }, { 0x8D, 'i' }, { 0x93, 'o' }, { 0x94, 'o' },
        { 0x95, 'o' }, { 0x96, 'o' }, { 0x9A, 'u' }, { 0x9C, 'u' }, { 0x91, 'n' }, { 0x92, 'o' },
        { 0x99, 'u' }, { 0x9B, 'u' }, { 0x8B, 'e' }, { 0x8C, 'i' }, { 0x8E, 'i' }, { 0x8F, 'i' },
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++)
    {
        unsigned char c = (unsigned char)text[i];
        if (c == 0xC3 && i + 1 < text.size())
        {
            char plain = 0;
            for (const Accent& entry : accents)
                if (entry.second == (unsigned char)text[i + 1])
                {
                    plain = entry.plain;
                    break;
                }
            if (plain)
            {
                out += plain;
                i++;
                continue;
            }
        }
        out += (char)std::tolower(c);
    }
    return out;
}

const char* sortName(int sort)
{
    switch (sort)
    {
        case 1: return "JOGADOS RECENTEMENTE";
        case 2: return "MAIS JOGADOS";
        case 3: return "A-Z";
        default: return "MINHA ORDEM";
    }
}
} // namespace

void HomeActivity::loadFilters()
{
    for (Tab tab : { Tab::Games, Tab::Homebrews })
    {
        RowFilter& filter = filterFor(tab);
        int sort          = std::atoi(config::get("sort_" + tabCode(tab), "0").c_str());
        filter.sort       = (sort >= 0 && sort <= 3) ? (SortMode)sort : SortMode::Mine;
        filter.favOnly    = config::getBool("favonly_" + tabCode(tab), false);
        filter.search.clear();
        favorites[tab == Tab::Games ? 0 : 1] = config::getList("fav_" + tabCode(tab));
    }
}

void HomeActivity::saveFilter(Tab tab)
{
    config::Batch batch;
    const RowFilter& filter = filterFor(tab);
    config::set("sort_" + tabCode(tab), std::to_string((int)filter.sort));
    config::setBool("favonly_" + tabCode(tab), filter.favOnly);
}

bool HomeActivity::isFavorite(Tab tab, const HomeGame& game)
{
    const auto& list = favorites[tab == Tab::Games ? 0 : 1];
    if (list.empty())
        return false;
    return std::find(list.begin(), list.end(), keyFor(game)) != list.end();
}

void HomeActivity::setFavorite(Tab tab, const std::string& key, bool on)
{
    auto& list = favorites[tab == Tab::Games ? 0 : 1];
    list.erase(std::remove(list.begin(), list.end(), key), list.end());
    if (on)
        list.push_back(key);
    config::setList("fav_" + tabCode(tab), list);
}

std::vector<size_t> HomeActivity::filteredIndices(Tab tab)
{
    const auto& list          = listFor(tab);
    const RowFilter& filter   = filterFor(tab);
    std::string needle        = foldText(filter.search);
    std::vector<size_t> out;
    out.reserve(list.size());
    for (size_t i = 0; i < list.size(); i++)
    {
        if (filter.favOnly && !isFavorite(tab, list[i]))
            continue;
        if (!needle.empty() && foldText(list[i].title).find(needle) == std::string::npos)
            continue;
        out.push_back(i);
    }
    // stable_sort: empates (ex.: homebrews sem tempo de jogo) ficam na ordem propria.
    switch (filter.sort)
    {
        case SortMode::Recent:
            std::stable_sort(out.begin(), out.end(),
                [&list](size_t a, size_t b) { return list[a].lastPlayed > list[b].lastPlayed; });
            break;
        case SortMode::MostPlayed:
            std::stable_sort(out.begin(), out.end(),
                [&list](size_t a, size_t b) { return list[a].playMinutes > list[b].playMinutes; });
            break;
        case SortMode::Alpha:
        {
            std::unordered_map<size_t, std::string> folded;
            for (size_t i : out)
                folded.emplace(i, foldText(list[i].title));
            std::stable_sort(out.begin(), out.end(),
                [&folded](size_t a, size_t b) { return folded[a] < folded[b]; });
            break;
        }
        default:
            break;
    }
    return out;
}

void HomeActivity::refreshFilterBar()
{
    if (!filterBar)
        return;
    bool system = currentTab == Tab::System;
    bool on     = !system && filterActive(currentTab);
    filterBar->setVisibility(on ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    // Na aba Sistema, X (filtrar) e ZL/ZR (mover) nao fazem nada: as dicas somem.
    // Faixa com no maximo 5 dicas: com jogo aberto o Y "Fechar jogo" entra e o ZL ZR sai;
    // com filtro ligado o B "Limpar" entra e o X sai (a barra do filtro ja mostra o estado).
    bool running = sysapp::appRunning();
    if (moveHint)
        moveHint->setVisibility(on || system || running ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (xHint)
        xHint->setVisibility(system || on ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (clearHint)
        clearHint->setVisibility(on ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    if (xHintLabel)
        xHintLabel->setText(tr(on ? "Filtro" : "Filtrar"));
    if (!on)
        return;
    const RowFilter& filter = filterFor(currentTab);
    std::string text;
    auto add = [&text](const std::string& part)
    {
        if (!text.empty())
            text += "  \xC2\xB7  ";
        text += part;
    };
    if (filter.sort != SortMode::Mine)
        add(tr(sortName((int)filter.sort)));
    if (filter.favOnly)
        add(tr("SO FAVORITOS"));
    if (!filter.search.empty())
        add(i18n::format(tr("busca: \"%s\""), filter.search.c_str()));
    filterLabel->setText(text);
    filterCount->setText(i18n::format(tr("%u de %u"), (unsigned)filteredIndices(currentTab).size(),
        (unsigned)listFor(currentTab).size()));
}

void HomeActivity::focusEntry(Tab tab, uint64_t programId, const std::string& nroPath)
{
    Row& row = rowFor(tab);
    if (!row.box || currentTab != tab || !onTop())
        return;
    for (brls::View* child : row.box->getChildren())
    {
        auto* card = dynamic_cast<brls::Box*>(child);
        if (!card || card->getChildren().empty())
            continue;
        auto* cover = dynamic_cast<CoverBox*>(card->getChildren()[0]);
        // Homebrew pelo caminho (o destaque guarda id 0 para .nro); jogo pelo id.
        if (cover && cover->nroPath == nroPath && (!nroPath.empty() || cover->programId == programId))
        {
            brls::Application::giveFocus(cover);
            return;
        }
    }
    focusRow(tab); // ficou fora do filtro ou dentro de uma pasta
}

void HomeActivity::applyFilterNow(Tab tab)
{
    rebuildRow(tab);
    if (tab != currentTab)
        return;
    refreshFilterBar();
    Row& row = rowFor(tab);
    if (!row.box || !row.box->getDefaultFocus())
    {
        // Nada para focar (filtro sem resultado): o destaque nao fica no jogo antigo.
        HomeGame empty;
        empty.title    = tr("Vazio");
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
    focusRow(tab);
}

void HomeActivity::clearFilter(Tab tab)
{
    filterFor(tab) = RowFilter {};
    saveFilter(tab);
    applyFilterNow(tab);
}

void HomeActivity::openFilterSheet()
{
    Tab tab      = currentTab;
    auto pending = std::make_shared<RowFilter>(filterFor(tab));
    auto token   = alive;

    auto* backdrop = new brls::Box(brls::Axis::ROW);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 150));
    backdrop->setJustifyContent(brls::JustifyContent::FLEX_END);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(470);
    panel->setPadding(28, 34, 0, 34);
    panel->setBackgroundColor(SURFACE);
    panel->addView(makeLabel(tr("ORDENAR E FILTRAR"), DISPLAY_BOLD, 40, INK));
    auto* sub = makeLabel(tr(tab == Tab::Games ? "Aba Jogos" : "Aba Homebrews"), TEXT, 18, MUTED);
    sub->setMarginTop(2);
    panel->addView(sub);

    // Bolinha de cada opcao: cheia quando esta escolhida.
    using Mark = std::pair<brls::Box*, std::function<bool()>>;
    auto marks   = std::make_shared<std::vector<Mark>>();
    auto refresh = [marks]
    {
        for (auto& mark : *marks)
            mark.first->setVisibility(mark.second() ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    };

    auto addSection = [panel](const std::string& title)
    {
        auto* label = makeLabel(tr(title), TEXT_BOLD, 15, MUTED);
        label->setMarginTop(16);
        label->setMarginBottom(7);
        panel->addView(label);
    };
    brls::View* first = nullptr;
    auto addOption    = [panel, marks, refresh, &first](const std::string& text, std::function<bool()> isOn,
                         std::function<void()> pick)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setHeight(46);
        row->setPadding(0, 18, 0, 18);
        row->setMarginBottom(5);
        row->setCornerRadius(10);
        row->setAlignItems(brls::AlignItems::CENTER);
        row->setBackgroundColor(CREAM);
        row->setFocusable(true);
        row->setHighlightCornerRadius(12);
        row->setHideHighlightBackground(true);
        auto* ring = new brls::Box(brls::Axis::ROW);
        ring->setDimensions(22, 22);
        ring->setCornerRadius(11);
        ring->setBorderColor(INK);
        ring->setBorderThickness(2);
        ring->setAlignItems(brls::AlignItems::CENTER);
        ring->setJustifyContent(brls::JustifyContent::CENTER);
        auto* dot = new brls::Box(brls::Axis::ROW);
        dot->setDimensions(10, 10);
        dot->setCornerRadius(5);
        dot->setBackgroundColor(INK);
        ring->addView(dot);
        row->addView(ring);
        auto* label = makeLabel(tr(text), TEXT_BOLD, 20, INK);
        label->setMarginLeft(14);
        row->addView(label);
        row->registerClickAction(
            [pick, refresh](brls::View*)
            {
                pick();
                refresh();
                return true;
            });
        row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
        marks->emplace_back(dot, std::move(isOn));
        panel->addView(row);
        if (!first)
            first = row;
    };

    addSection("ORDEM");
    for (int sort = 0; sort < 4; sort++)
    {
        const char* names[] = { "Minha ordem", "Jogados recentemente", "Mais jogados", "A-Z" };
        addOption(names[sort], [pending, sort] { return (int)pending->sort == sort; },
            [pending, sort] { pending->sort = (SortMode)sort; });
    }
    addSection("MOSTRAR");
    addOption("Todos", [pending] { return !pending->favOnly; }, [pending] { pending->favOnly = false; });
    addOption("So favoritos", [pending] { return pending->favOnly; }, [pending] { pending->favOnly = true; });

    addSection("BUSCAR");
    auto* search = new brls::Box(brls::Axis::ROW);
    search->setHeight(46);
    search->setPadding(0, 18, 0, 18);
    search->setCornerRadius(10);
    search->setAlignItems(brls::AlignItems::CENTER);
    search->setBackgroundColor(CREAM);
    search->setFocusable(true);
    search->setHighlightCornerRadius(12);
    search->setHideHighlightBackground(true);
    auto* searchText = makeLabel("", TEXT_BOLD, 20, INK);
    search->addView(searchText);
    auto showSearch = [pending, searchText]
    {
        searchText->setText(pending->search.empty() ? std::string(tr("Digite parte do nome")) : "\"" + pending->search + "\"");
        searchText->setTextColor(pending->search.empty() ? MUTED : INK);
    };
    showSearch();
    search->registerClickAction(
        [pending, showSearch](brls::View*)
        {
            std::string text;
            if (askText(tr("Buscar pelo nome"), pending->search, 32, text))
            {
                // Sem espacos nas pontas (busca "mario " nao acharia "Mario Kart").
                size_t start = text.find_first_not_of(' ');
                size_t end   = text.find_last_not_of(' ');
                pending->search = start == std::string::npos ? "" : text.substr(start, end - start + 1);
                showSearch();
            }
            return true;
        });
    search->addGestureRecognizer(new brls::TapGestureRecognizer(search));
    panel->addView(search);
    auto* note = makeLabel(tr("A busca tambem olha dentro das pastas e some ao reiniciar a HOME."), TEXT, 16, MUTED);
    note->setSingleLine(false);
    note->setMarginTop(8);
    panel->addView(note);

    panel->addView(new brls::Padding());
    auto* footer = new brls::Box(brls::Axis::ROW);
    footer->setHeight(64);
    footer->setShrink(0);
    footer->setAlignItems(brls::AlignItems::CENTER);
    // Painel estreito: com a margem de 30 da barra principal, as tres dicas eram cortadas.
    brls::Box* footerHints[] = { makeHint("A", "Escolher"), makeHint("Y", "Limpar"), makeHint("B", "Fechar") };
    for (auto* h : footerHints)
    {
        h->setMarginRight(h == footerHints[2] ? 0 : 18);
        footer->addView(h);
    }
    panel->addView(footer);
    backdrop->addView(panel);
    refresh();

    // Fechar aplica o que mudou. A fileira so e refeita com a HOME no topo
    // (o foco salvo do painel apontaria para uma capa apagada).
    auto close = [this, token, tab, pending](brls::View*)
    {
        brls::Application::popActivity(brls::TransitionAnimation::FADE,
            [this, token, tab, pending]
            {
                if (!*token)
                    return;
                RowFilter& filter = filterFor(tab);
                if (filter.sort == pending->sort && filter.favOnly == pending->favOnly &&
                    filter.search == pending->search)
                    return;
                filter = *pending;
                saveFilter(tab);
                closeOverlays([this, token, tab] { if (*token) applyFilterNow(tab); });
            });
        return true;
    };
    backdrop->registerAction("Fechar", brls::BUTTON_B, close);
    backdrop->registerAction("Fechar", brls::BUTTON_X, close, true);
    backdrop->registerAction("Limpar", brls::BUTTON_Y,
        [pending, refresh, showSearch](brls::View*)
        {
            *pending = RowFilter {};
            refresh();
            showSearch();
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    if (first)
        brls::Application::giveFocus(first);
}

// ------------------------------------------------------------- ordem e pastas

std::string HomeActivity::keyFor(const HomeGame& game)
{
    if (!game.nroPath.empty())
        return game.nroPath;
    char text[24];
    std::snprintf(text, sizeof text, "%016lX", (unsigned long)game.programId);
    return text;
}

void HomeActivity::applyOrder(Tab tab)
{
    auto order = config::getList(config::layoutKey("order_" + tabCode(tab)));
    if (order.empty())
        return;
    auto& list = listFor(tab);
    // Itens da ordem salva primeiro (na ordem salva); novos itens depois, em ordem alfabetica.
    // Posicao de cada item calculada uma vez (antes era um find por comparacao: O(n^2 log n)).
    std::unordered_map<std::string, size_t> position;
    for (size_t i = 0; i < order.size(); i++)
        position.emplace(order[i], i);
    std::vector<std::pair<size_t, HomeGame>> keyed;
    keyed.reserve(list.size());
    for (auto& item : list)
    {
        auto found = position.find(keyFor(item));
        keyed.emplace_back(found == position.end() ? order.size() : found->second, std::move(item));
    }
    std::stable_sort(keyed.begin(), keyed.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < list.size(); i++)
        list[i] = std::move(keyed[i].second);
    // Atalhos fixos ficam na frente, qualquer que seja a ordem salva: Loja e depois Equinox.
    std::stable_partition(list.begin(), list.end(), [](const HomeGame& game) { return game.pinned && game.store; });
    std::stable_partition(list.begin(), list.end(), [](const HomeGame& game) { return game.pinned; });
}

std::unordered_map<std::string, std::string> HomeActivity::folderMap(Tab tab)
{
    std::unordered_map<std::string, std::string> map;
    for (const auto& name : folderNames(tab))
        for (const auto& key : config::getList(config::layoutKey("folder_" + tabCode(tab) + "_" + name)))
            map.emplace(key, name); // a primeira pasta vence, igual ao folderOf
    // Atalho fixo nunca entra em pasta (mesmo se uma pasta antiga o lista).
    for (const auto& item : listFor(tab))
        if (item.pinned)
            map.erase(keyFor(item));
    return map;
}

void HomeActivity::saveOrder(Tab tab)
{
    std::vector<std::string> keys;
    for (const auto& item : listFor(tab))
        keys.push_back(keyFor(item));
    config::setList(config::layoutKey("order_" + tabCode(tab)), keys);
}

std::vector<std::string> HomeActivity::folderNames(Tab tab)
{
    return config::getList(config::layoutKey("folders_" + tabCode(tab)));
}

std::string HomeActivity::folderOf(Tab tab, const std::string& key)
{
    for (const auto& name : folderNames(tab))
    {
        auto members = config::getList(config::layoutKey("folder_" + tabCode(tab) + "_" + name));
        if (std::find(members.begin(), members.end(), key) != members.end())
            return name;
    }
    return "";
}

void HomeActivity::setFolder(Tab tab, const std::string& key, const std::string& folder)
{
    config::Batch batch; // varias chaves mudam: grava o config.ini uma vez so, no fim
    auto names = folderNames(tab);
    for (const auto& name : names)
    {
        std::string id = config::layoutKey("folder_" + tabCode(tab) + "_" + name);
        auto members   = config::getList(id);
        members.erase(std::remove(members.begin(), members.end(), key), members.end());
        if (name == folder)
            members.push_back(key);
        config::setList(id, members);
    }
    if (!folder.empty() && std::find(names.begin(), names.end(), folder) == names.end())
    {
        names.push_back(folder);
        config::setList(config::layoutKey("folders_" + tabCode(tab)), names);
        config::setList(config::layoutKey("folder_" + tabCode(tab) + "_" + folder), { key });
    }
    // Pastas vazias somem.
    std::vector<std::string> kept;
    for (const auto& name : names)
        if (!config::getList(config::layoutKey("folder_" + tabCode(tab) + "_" + name)).empty())
            kept.push_back(name);
        else
            config::set(config::layoutKey("folder_" + tabCode(tab) + "_" + name), "");
    config::setList(config::layoutKey("folders_" + tabCode(tab)), kept);
}

std::vector<size_t> HomeActivity::folderMembers(Tab tab, const std::string& folder)
{
    std::vector<size_t> out;
    const auto& list    = listFor(tab);
    const auto folders = folderMap(tab);
    for (size_t i = 0; i < list.size(); i++)
    {
        auto found = folders.find(keyFor(list[i]));
        if (found != folders.end() && found->second == folder)
            out.push_back(i);
    }
    return out;
}

namespace
{
// Miniaturas 2x2 dos primeiros itens da pasta.
class FolderPreview : public brls::View
{
  public:
    struct Item
    {
        int texture = 0; // 0: quadrado na cor do item ate a capa chegar (applyIcon)
        NVGcolor color {};
        uint64_t programId = 0;
        std::string nroPath;
    };

    explicit FolderPreview(std::vector<Item> items)
        : items(std::move(items))
    {
    }

    // Capa decodificada em segundo plano: troca o quadrado de cor pela imagem.
    bool setTexture(uint64_t programId, const std::string& nroPath, int texture)
    {
        for (auto& item : items)
            if (item.programId == programId && item.nroPath == nroPath)
            {
                item.texture = texture;
                return true;
            }
        return false;
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float gap  = 10;
        float cell = (width - gap * 3) / 2;
        for (size_t i = 0; i < items.size() && i < 4; i++)
        {
            float cx = x + gap + (float)(i % 2) * (cell + gap);
            float cy = y + gap + (float)(i / 2) * (cell + gap);
            nvgBeginPath(vg);
            nvgRoundedRect(vg, cx, cy, cell, cell, 6);
            if (items[i].texture)
                nvgFillPaint(vg, nvgImagePattern(vg, cx, cy, cell, cell, 0, items[i].texture, getAlpha()));
            else
                nvgFillColor(vg, a(items[i].color));
            nvgFill(vg);
        }
    }

  private:
    std::vector<Item> items;
};
} // namespace

brls::Box* HomeActivity::makeFolderCard(const std::string& folder, Tab tab)
{
    auto members = folderMembers(tab, folder);
    auto& list   = listFor(tab);

    auto* card = new brls::Box(brls::Axis::COLUMN);
    card->setMarginRight(18);
    card->setAlignItems(brls::AlignItems::CENTER);
    char title[96];
    std::snprintf(title, sizeof title, "%s (%u)", folder.c_str(), (unsigned)members.size());
    auto* name = makeLabel(title, TEXT_BOLD, 19, INK);
    name->setMarginTop(14);

    auto* cover = new CoverBox(card, name);
    cover->setCornerRadius(10);
    cover->setBackgroundColor(BAND);
    cover->setClipsToBounds(true);
    cover->setFocusable(true);
    cover->setHighlightPadding(6); // anel na tinta por fora da faixa creme do CoverBox
    cover->setHighlightCornerRadius(15);
    cover->setHideHighlightBackground(true);
    cover->setRowStyle(true);
    // Sem decodificar aqui (isto travava a tela ao montar a fileira): capa que ainda
    // nao chegou fica como um quadrado de cor e o showIcon troca depois.
    std::vector<FolderPreview::Item> items;
    bool missing = false;
    for (size_t i = 0; i < members.size() && i < 4; i++)
    {
        const HomeGame& member = list[members[i]];
        items.push_back({ member.texture, member.color, member.programId, member.nroPath });
        missing = missing || !member.texture;
    }
    if (missing)
        queueIcons();
    auto* preview = new FolderPreview(std::move(items));
    preview->setDimensions(COVER_SMALL, COVER_SMALL);
    cover->image = preview;
    cover->addView(preview);
    card->addView(cover);
    card->addView(name);

    cover->getFocusEvent()->subscribe(
        [this, folder, tab, members](brls::View*)
        {
            HomeGame fake;
            fake.title    = folder;
            fake.monogram = initials(folder);
            fake.color    = BAND;
            char text[64];
            std::snprintf(text, sizeof text, tr("Pasta com %u itens"), (unsigned)members.size());
            fake.studio = text;
            updateHero(fake);
            if (heroEyebrow)
                heroEyebrow->setText(tr("PASTA"));
        });
    cover->registerClickAction(
        [this, folder, tab](brls::View*)
        {
            openFolder(folder, tab);
            return true;
        });
    cover->addGestureRecognizer(new brls::TapGestureRecognizer(cover));
    return card;
}

void HomeActivity::openFolder(const std::string& folder, Tab tab)
{
    auto members = folderMembers(tab, folder);
    if (members.empty())
        return;

    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(1100);
    panel->setHeight(600);
    panel->setPadding(30, 40, 20, 40);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    panel->addView(makeLabel(upper(folder), DISPLAY, 48, INK));

    auto* scroll = new brls::ScrollingFrame();
    scroll->setGrow(1);
    scroll->setMarginTop(18);
    auto* grid = new brls::Box(brls::Axis::COLUMN);
    grid->setPadding(8, 8, 8, 8);
    brls::Box* line   = nullptr;
    brls::View* first = nullptr;
    auto& list        = listFor(tab);
    for (size_t n = 0; n < members.size(); n++)
    {
        if (n % 5 == 0)
        {
            line = new brls::Box(brls::Axis::ROW);
            line->setMarginBottom(20);
            grid->addView(line);
        }
        auto* card = makeCard(list[members[n]], members[n], tab, false);
        line->addView(card);
        if (!first)
            first = card->getDefaultFocus();
    }
    scroll->setContentView(grid);
    panel->addView(scroll);
    backdrop->addView(panel);
    backdrop->registerAction("Voltar", brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });
    brls::Application::pushActivity(new OverlayActivity(backdrop));
    if (first)
        brls::Application::giveFocus(first);
}

void HomeActivity::chooseFolder(size_t index, Tab tab)
{
    auto& list = listFor(tab);
    if (index >= list.size())
        return;
    std::string key = keyFor(list[index]);
    auto names      = folderNames(tab);
    std::vector<std::string> options = names;
    options.push_back(tr("Nova pasta..."));
    std::string current = folderOf(tab, key);
    int selected        = -1;
    for (size_t i = 0; i < names.size(); i++)
        if (names[i] == current)
            selected = (int)i;
    auto token = alive;
    chooseOption(tr("Escolha a pasta"), options, selected,
        [this, token, key, tab, names](int pick)
        {
            if (!*token)
                return;
            std::string folder;
            if (pick < (int)names.size())
                folder = names[(size_t)pick];
            else
            {
                if (!askText(tr("Nome da pasta"), "", 24, folder))
                    return;
                // '|' e '=' quebram o config.ini.
                folder.erase(std::remove_if(folder.begin(), folder.end(),
                                 [](char c) { return c == '|' || c == '=' || c == '\n' || c == '\r'; }),
                    folder.end());
                if (folder.empty())
                    return;
            }
            setFolder(tab, key, folder);
            rebuildRow(tab);
            focusItem(tab, 0);
            showToast(i18n::format(tr("Movido para a pasta %s"), folder.c_str()));
        });
}

void HomeActivity::moveItem(size_t index, Tab tab, int delta)
{
    auto& list = listFor(tab);
    if (index >= list.size() || list[index].pinned)
        return;
    // Vizinho visivel (itens dentro de pastas nao aparecem na fileira).
    const auto folders = folderMap(tab);
    auto folderAt      = [&](size_t i)
    {
        auto found = folders.find(keyFor(list[i]));
        return found == folders.end() ? std::string() : found->second;
    };
    long other = (long)index;
    do
        other += delta;
    while (other >= 0 && other < (long)list.size() && !folderAt((size_t)other).empty());
    if (other < 0 || other >= (long)list.size() || list[(size_t)other].pinned)
        return;
    std::swap(list[index], list[(size_t)other]);
    saveOrder(tab);
    rebuildRow(tab);
    // Foco no cartao movido: posicao visivel do item na fileira.
    size_t visible = 0;
    std::vector<std::string> seen;
    for (size_t i = 0; i < list.size(); i++)
    {
        if ((long)i == other)
            break;
        std::string folder = folderAt(i);
        if (folder.empty())
            visible++;
        else if (std::find(seen.begin(), seen.end(), folder) == seen.end())
        {
            seen.push_back(folder);
            visible++;
        }
    }
    focusItem(tab, visible);
}

void HomeActivity::closeOverlays(std::function<void()> then, int tries)
{
    auto token = alive;
    // Uma tela ainda entrando ou saindo (o borealis bloqueia a entrada durante a
    // animacao) continua na pilha: fechar "a de cima" agora fecharia a mesma tela
    // duas vezes. Espera a pilha assentar.
    if (brls::Application::isInputBlocks() && tries > 0)
    {
        brls::delay(50,
            [this, token, then, tries]
            {
                if (*token)
                    closeOverlays(then, tries - 1);
            });
        return;
    }
    auto stack = brls::Application::getActivitiesStack();
    if (stack.empty() || stack.back() == this)
    {
        if (then)
            then();
        return;
    }
    // Bloqueio (ou o preto de saida dele) por cima: nao e painel, nao fecha.
    // Espera ele sair e continua depois.
    if (dynamic_cast<LockActivity*>(stack.back()))
    {
        brls::delay(500,
            [this, token, then]
            {
                if (*token)
                    closeOverlays(then);
            });
        return;
    }
    brls::Application::popActivity(brls::TransitionAnimation::FADE,
        [this, token, then]
        {
            if (*token)
                closeOverlays(then);
        });
}

bool HomeActivity::onTop()
{
    auto stack = brls::Application::getActivitiesStack();
    return !stack.empty() && stack.back() == this;
}

void HomeActivity::dropFocus()
{
    if (onTop())
        brls::Application::giveFocus(nullptr);
}

void HomeActivity::focusRow(Tab tab)
{
    if (!onTop() || tab == Tab::System)
        return;
    Row& row          = rowFor(tab);
    brls::View* first = row.box ? row.box->getDefaultFocus() : nullptr;
    if (!first)
        first = tab == Tab::Games ? navGamesItem.wrap : navHomebrewsItem.wrap;
    if (first)
        brls::Application::giveFocus(first);
}

void HomeActivity::focusItem(Tab tab, size_t position)
{
    Row& row = rowFor(tab);
    if (!row.box || currentTab != tab || !onTop())
        return;
    auto& children = row.box->getChildren();
    if (children.empty())
        return;
    if (position >= children.size())
        position = children.size() - 1;
    brls::View* target = children[position]->getDefaultFocus();
    if (target)
        brls::Application::giveFocus(target);
}

// Jogo/homebrew aberto vai para o primeiro lugar da fileira (e fica la, como no
// HOME original). Chamado quando o HOME volta para a frente.
void HomeActivity::runningToFront()
{
    if (!sysapp::appRunning())
        return;
    // Com outra tela por cima (bloqueio, menus), o foco salvo na pilha do borealis
    // pode ser um cartao desta fileira: refazer a fileira agora deixaria esse
    // ponteiro solto. Fica para quando a HOME voltar ao topo.
    auto top = brls::Application::getActivitiesStack();
    if (top.empty() || top.back() != this)
    {
        pendingToFront = true;
        return;
    }
    pendingToFront  = false;
    std::string nro = runningEntry();
    uint64_t id     = sysapp::runningProgramId();
    Tab tab         = nro.empty() ? Tab::Games : Tab::Homebrews;
    auto& list      = listFor(tab);
    auto it         = std::find_if(list.begin(), list.end(), [&](const HomeGame& g)
        { return nro.empty() ? (id && g.programId == id) : g.nroPath == nro; });
    if (it == list.end())
        return;
    // Atalhos fixos continuam na frente: o app aberto fica logo depois deles.
    // Um atalho fixo aberto (Equinox) nao sai do lugar, so ganha o foco.
    auto front = it->pinned ? it : list.begin() + (long)pinnedCount(list);
    if (it > front)
    {
        std::rotate(front, it, it + 1);
        saveOrder(tab);
        rebuildRow(tab);
    }
    if (tab != currentTab)
        return;
    size_t position = (size_t)(front - list.begin());
    updateHero(list[position]);
    if (filterActive(tab))
    {
        // Fileira filtrada: a posicao na lista nao e a posicao na tela.
        focusEntry(tab, list[position].programId, list[position].nroPath);
        return;
    }
    if (position == 0)
        focusRow(tab);
    else
        focusItem(tab, position);
}

void HomeActivity::reloadList(Tab tab)
{
    // Ler a lista (ns + pdm, um pedido por jogo; ou os .nro do cartao SD) leva um
    // tempo: le numa thread de trabalho e so troca a fileira, na thread da tela,
    // quando tudo chegou. Pedido durante a leitura: le de novo depois.
    ListLoad& load = loadFor(tab);
    if (load.loading)
    {
        load.redo = true;
        return;
    }
    load.loading = true;
    load.redo    = false;
    auto token   = alive;
    unsigned gen = load.gen;
    bool ready   = nsReady;
    brls::async(
        [this, token, tab, gen, ready]
        {
            auto list = std::make_shared<std::vector<HomeGame>>(
                tab == Tab::Games ? collectGames(ready) : collectHomebrews());
            brls::sync(
                [this, token, tab, gen, list]
                {
                    if (!*token)
                        return;
                    ListLoad& load = loadFor(tab);
                    load.loading   = false;
                    // Outra troca da lista no meio, ou pedido novo: le de novo.
                    if (gen != load.gen || load.redo)
                    {
                        load.redo = false;
                        reloadList(tab);
                        return;
                    }
                    applyList(tab, std::move(*list));
                    if (tab == Tab::Games)
                        refreshStatsTile();
                });
        });
}

void HomeActivity::refreshStatsTile()
{
    if (!statsValue)
        return;
    // Tempo total de todos os jogos instalados (o mesmo numero do destaque, somado).
    uint64_t totalMinutes = 0;
    for (const auto& game : games)
        totalMinutes += game.playMinutes;
    statsValue->setText(totalMinutes >= 60
            ? i18n::format(tr("%s h jogadas"), stats::thousands(totalMinutes / 60).c_str())
            : std::string(tr("historico de jogo")));
}

namespace
{
// Identidade de um item para reaproveitar a capa: mesmo jogo/arquivo, nome e versao
// (e, no homebrew, mesmo tamanho: um .nro trocado no mesmo caminho e outro app).
std::string itemSignature(const HomeGame& game)
{
    std::string sig = game.nroPath.empty() ? std::to_string(game.programId) : game.nroPath;
    sig += '\n';
    sig += game.title;
    sig += '\n';
    sig += game.version;
    if (!game.nroPath.empty())
        sig += '\n' + std::to_string(game.sizeBytes);
    if (game.missing)
        sig += "\nmissing"; // atalho nao instalado != o mesmo app ja instalado
    if (!game.shortcutId.empty())
        sig += "\n" + game.target + "\n" + game.args; // shortcuts.ini editado no PC
    // Selos da loja (ATUALIZAR, numero no cartao da Loja) mudam a fileira.
    if (game.storeUpdate)
        sig += "\nupdate " + game.storeVersion;
    if (game.store)
        sig += "\nstore " + std::to_string(game.storeUpdates) + " " + std::to_string(game.storeInstalled) + " "
             + std::to_string(game.storeCatalog) + " " + std::to_string(game.storeTime);
    return sig;
}
} // namespace

bool HomeActivity::mergeList(Tab tab, std::vector<HomeGame>& fresh)
{
    std::vector<HomeGame>& old = listFor(tab);
    std::unordered_map<std::string, size_t> bySig;
    bySig.reserve(old.size());
    std::vector<std::string> before;
    before.reserve(old.size());
    for (size_t i = 0; i < old.size(); i++)
    {
        before.push_back(itemSignature(old[i]));
        bySig.emplace(before.back(), i);
    }

    for (auto& game : fresh)
    {
        auto found = bySig.find(itemSignature(game));
        if (found == bySig.end())
            continue;
        HomeGame& prev = old[found->second];
        // Capa ja pronta (ou que ja falhou): nao decodifica de novo.
        game.texture       = prev.texture;
        game.customChecked = prev.customChecked;
        game.iconFailed    = prev.iconFailed;
        if (prev.texture)
            std::vector<unsigned char>().swap(game.icon);
        prev.texture = 0; // passou para a lista nova: nao libera
        if (tab == Tab::Games)
        {
            game.sizeBytes   = prev.sizeBytes;
            game.sizeKnown   = prev.sizeKnown;
            game.sizePending = prev.sizePending;
        }
    }

    // Lista nova no lugar, na ordem salva; texturas que sobraram (itens que sairam
    // ou mudaram) sao liberadas por quem chamou, depois de soltar os cartoes.
    std::swap(old, fresh);
    applyOrder(tab);
    if (old.size() != before.size())
        return false;
    for (size_t i = 0; i < old.size(); i++)
        if (itemSignature(old[i]) != before[i])
            return false;
    return true;
}

void HomeActivity::applyList(Tab tab, std::vector<HomeGame> list)
{
    ListLoad& load = loadFor(tab);
    Row& row       = rowFor(tab);
    bool focused   = currentTab == tab;
    // Remontar a fileira com outra tela por cima deixaria o foco salvo dela
    // apontando para um cartao destruido: espera a home voltar ao topo.
    if (focused && !onTop() && !listFor(tab).empty())
    {
        load.dirty      = true;
        load.quietTicks = 2;
        return;
    }

    bool firstLoad                 = load.gen == 0; // fileira ainda mostra "Carregando..."
    std::vector<HomeGame> previous = std::move(list);
    bool same = mergeList(tab, previous); // previous agora guarda a lista antiga
    load.gen++;

    if (same && !firstLoad)
    {
        // Mesmos itens na mesma ordem: os cartoes continuam validos (mesmas texturas).
        // So atualiza o destaque (tempo de jogo, ultima vez).
        freeTextures(previous); // vazio: tudo foi reaproveitado
        if (!focused)
            return;
        // "Jogados recentemente"/"Mais jogados": a ordem mostrada depende do tempo de
        // jogo que acabou de chegar. Remonta e volta ao jogo do destaque.
        SortMode sort = filterFor(tab).sort;
        if (filterActive(tab) && (sort == SortMode::Recent || sort == SortMode::MostPlayed))
        {
            uint64_t id     = heroProgramId;
            std::string nro = heroNroPath;
            applyFilterNow(tab);
            focusEntry(tab, id, nro);
            return;
        }
        for (const auto& game : listFor(tab))
        {
            bool inHero = game.nroPath.empty() ? (game.programId && game.programId == heroProgramId)
                                               : game.nroPath == heroNroPath;
            if (inHero)
            {
                updateHero(game);
                break;
            }
        }
        return;
    }

    if (focused)
        dropFocus();
    if (row.box)
        row.box->clearViews(true);
    if (heroIcon && focused)
        static_cast<TextureView*>(heroIcon)->setTexture(0);
    freeTextures(previous);
    rebuildRow(tab);
    if (!focused)
        return;
    const auto& current = listFor(tab);
    if (!current.empty())
        updateHero(current.front());
    else
    {
        // Tira o "Carregando..." do boot quando a lista esta vazia.
        HomeGame empty;
        empty.title    = tr("Vazio");
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
    focusRow(tab);
}

void HomeActivity::queueIcons()
{
    if (iconBusy)
        return;
    // Primeiro a aba aberta, depois a outra.
    Tab order[2] = { Tab::Games, Tab::Homebrews };
    if (currentTab == Tab::Homebrews)
        std::swap(order[0], order[1]);
    for (Tab tab : order)
    {
        for (auto& game : listFor(tab))
        {
            if (game.texture || game.iconFailed || (game.customChecked && game.icon.empty()))
                continue;
            // A busca da capa personalizada le o tema/config: fica nesta thread.
            // customChecked so vira true no applyIcon: se o textureFor (pasta, bloqueio)
            // pegar este item no meio, ele mesmo ainda procura a capa personalizada.
            std::string custom;
            if (!game.customChecked)
                custom = customIconPath(game);
            auto jpeg       = std::make_shared<std::vector<unsigned char>>(game.icon);
            uint64_t id     = game.programId;
            std::string nro = game.nroPath;
            auto token      = alive;
            iconBusy        = true;
            brls::async(
                [this, token, tab, id, nro, custom, jpeg]
                {
                    int width = 0, height = 0;
                    unsigned char* data = nullptr;
                    if (!custom.empty() && imageFits(custom, 512, 512))
                        data = stbi_load(custom.c_str(), &width, &height, nullptr, 4);
                    if (!data && !jpeg->empty())
                        data = stbi_load_from_memory(jpeg->data(), (int)jpeg->size(), &width, &height, nullptr, 4);
                    std::shared_ptr<unsigned char> pixels(data, [](unsigned char* p) { if (p) stbi_image_free(p); });
                    // Capa personalizada pode ter ate 512 px (1 MB de textura): reduz para
                    // o tamanho do icone do sistema, que ja cobre o cartao no modo TV.
                    int smallW = 0, smallH = 0;
                    if (unsigned char* small = shrinkRGBA(data, width, height, ICON_MAX_SIDE, smallW, smallH))
                    {
                        pixels.reset(small, [](unsigned char* p) { std::free(p); });
                        width  = smallW;
                        height = smallH;
                    }
                    brls::sync(
                        [this, token, tab, id, nro, pixels, width, height]
                        {
                            if (!*token)
                                return;
                            iconBusy = false;
                            applyIcon(tab, id, nro, pixels, width, height);
                            queueIcons();
                        });
                });
            return;
        }
    }
}

void HomeActivity::applyIcon(Tab tab, uint64_t programId, const std::string& nroPath,
    std::shared_ptr<unsigned char> pixels, int width, int height)
{
    // A lista pode ter sido trocada (recarga, ordem): procura o item de novo.
    HomeGame* game = nullptr;
    for (auto& entry : listFor(tab))
        if (entry.programId == programId && entry.nroPath == nroPath)
        {
            game = &entry;
            break;
        }
    if (!game)
        return; // sumiu da lista
    // Se o textureFor (pasta, bloqueio) ja decodificou no meio, descarta estes pixels
    // mas ainda atualiza o cartao, que pode estar com o monograma.
    if (!game->texture)
    {
        game->customChecked = true;
        if (pixels && width > 0 && height > 0)
            game->texture = nvgCreateImageRGBA(brls::Application::getNVGContext(), width, height, 0, pixels.get());
        if (!game->texture)
        {
            game->iconFailed = true; // fica o monograma, sem tentar de novo
            return;
        }
        std::vector<unsigned char>().swap(game->icon);
    }
    showIcon(tab, *game);
}

// Poe a textura ja pronta no cartao da fileira (se ainda mostra o monograma) e no destaque.
void HomeActivity::showIcon(Tab tab, const HomeGame& game)
{
    if (!game.texture)
        return;
    uint64_t programId        = game.programId;
    const std::string& nroPath = game.nroPath;
    Row& row = rowFor(tab);
    if (row.box)
    {
        for (brls::View* child : row.box->getChildren())
        {
            auto* card = dynamic_cast<brls::Box*>(child);
            if (!card || card->getChildren().empty())
                continue;
            auto* cover = dynamic_cast<CoverBox*>(card->getChildren()[0]);
            if (!cover)
                continue;
            if (cover->programId == programId && cover->nroPath == nroPath)
            {
                cover->setTexture(game.texture);
                break;
            }
            // Item dentro de uma pasta: atualiza a miniatura do cartao da pasta.
            auto* preview = dynamic_cast<FolderPreview*>(cover->image);
            if (preview && preview->setTexture(programId, nroPath, game.texture))
                break;
        }
    }
    bool inHero = nroPath.empty() ? (programId && programId == heroProgramId) : nroPath == heroNroPath;
    if (inHero && tab == currentTab)
        updateHero(game);
}

std::string HomeActivity::statusText()
{
    std::string out;
    std::string type, ssid, ip;
    int strength = 0;
    if (readNetwork(type, ssid, strength, ip))
        out = type == "Cabo" ? std::string(tr("Cabo")) : "Wi-Fi " + std::string((size_t)std::max(0, std::min(strength, 3)), '|');
    else
        out = tr("Sem rede");
#ifdef __SWITCH__
    u32 percentage = 0;
    if (psmReady && R_SUCCEEDED(psmGetBatteryChargePercentage(&percentage)))
    {
        PsmChargerType charger = PsmChargerType_Unconnected;
        psmGetChargerType(&charger);
        char text[32];
        std::snprintf(text, sizeof text, "     %u%%%s", (unsigned)percentage, charger != PsmChargerType_Unconnected ? " +" : "");
        out += text;
    }
#endif
    return out;
}

bool HomeActivity::lockStillUp()
{
    if (!lockShown)
        return false;
    auto stack   = brls::Application::getActivitiesStack();
    bool inStack = lockActivity && std::find(stack.begin(), stack.end(), (brls::Activity*)lockActivity) != stack.end();
    if (inStack && !lockActivity->stuckLeaving())
        return true;
    // O bloqueio saiu sem avisar (ou a saida travou): sem isso o HOME ficava
    // "tratado" pelo bloqueio para sempre e o power nao mostrava outro.
    sysapp::log("bloqueio preso: pilha=%d", inStack);
    if (inStack && stack.back() == lockActivity)
        brls::Application::popActivity(brls::TransitionAnimation::NONE, [] {});
    ++lockGen;
    lockShown    = false;
    lockActivity = nullptr;
    return false;
}

void HomeActivity::dropLeavingLock()
{
    if (!lockLeaving)
        return;
    // Com algo por cima (menu de energia), o preto fica na pilha e guardado aqui;
    // sai quando voltar ao topo (LockActivity::onResume -> onBackOnTop).
    auto stack = brls::Application::getActivitiesStack();
    if (stack.empty() || stack.back() != lockLeaving)
        return;
    lockLeaving = nullptr;
    brls::Application::popActivity(brls::TransitionAnimation::NONE, [] {});
    if (pendingToFront)
        runningToFront();
}

// Bloqueio ja desbloqueado (preto, jogo entregue) voltou ao topo: tira ele.
// Usa o proprio ponteiro (lockLeaving pode ja apontar para outro bloqueio) e so
// compara com a pilha, sem acessar o objeto, que pode ter sido apagado.
void HomeActivity::dropLeavingLockSoon(brls::Activity* lock, int tries)
{
    auto token = alive;
    brls::delay(50, [this, token, lock, tries]
        {
            if (!*token)
                return;
            auto stack = brls::Application::getActivitiesStack();
            if (std::find(stack.begin(), stack.end(), lock) == stack.end())
            {
                if (lockLeaving == lock)
                    lockLeaving = nullptr; // saiu por outro caminho
                return;
            }
            if (stack.back() != lock)
            {
                if (tries > 1)
                    dropLeavingLockSoon(lock, tries - 1); // a tela de cima ainda esta saindo
                return;
            }
            if (lockLeaving == lock)
                lockLeaving = nullptr;
            brls::Application::popActivity(brls::TransitionAnimation::NONE, [] {});
            if (pendingToFront)
                runningToFront();
        });
}

void HomeActivity::showLock(bool resumeAfter, bool dark)
{
    if (lockStillUp())
        return;
    dropLeavingLock(); // o preto antigo ainda na pilha (o jogo seguia na frente)
    lockShown = true;
    sysapp::log("bloqueio resume=%d dark=%d", resumeAfter, dark);

    LockInfo info;
    info.userName = profileName;
    info.avatar   = avatar;
    if (sysapp::appRunning())
    {
        std::string nro = runningEntry();
        uint64_t id     = sysapp::runningProgramId();
        auto& list      = nro.empty() ? games : homebrews;
        for (auto& entry : list)
            if (nro.empty() ? entry.programId == id : entry.nroPath == nro)
            {
                info.pausedTitle    = entry.title;
                // Sem decodificar aqui (o bloqueio aparece na volta do sono): capa que
                // a fila ainda nao fez fica no monograma do bloqueio.
                info.pausedTexture  = entry.texture;
                if (!entry.texture)
                    queueIcons();
                info.pausedColor    = entry.color;
                info.pausedMonogram = entry.monogram;
                break;
            }
        if (info.pausedTitle.empty())
        {
            info.pausedTitle    = tr(nro.empty() ? "Jogo aberto" : "Homebrew aberto");
            info.pausedColor    = MUTED;
            info.pausedMonogram = "?";
        }
    }
    info.status = [this] { return statusText(); };

    auto token   = alive;
    unsigned gen = ++lockGen;
    lockActivity = new LockActivity(std::move(info), resumeAfter,
        [this, token, gen](LockActivity* still)
        {
            if (!*token || gen != lockGen)
                return;
            sysapp::log("desbloqueou preto=%d app=%d", still != nullptr, sysapp::appRunning());
            lockShown    = false;
            lockActivity = nullptr;
            if (!still)
            {
                // Ja saiu com fade (e da pilha), a HOME fica.
                if (pendingToFront)
                    runningToFront();
                else if (pendingRebootPrompt)
                    brls::delay(400, [this, token] {
                        if (*token && !lockShown)
                            showRebootPrompt();
                    });
                else if (pendingWhatsNew)
                    brls::delay(400, [this, token] {
                        if (*token && !lockShown && pendingWhatsNew)
                        {
                            pendingWhatsNew = false;
                            whats_new::showAfterUpdate();
                        }
                    });
                return;
            }
            // Tela preta: volta ao jogo e o bloqueio sai quando a HOME voltar.
            // Se o jogo sumiu ou nao voltou, sai agora e mostra a HOME.
            lockLeaving = still;
            if (!sysapp::appRunning() || R_FAILED(sysapp::resumeApplication()))
                dropLeavingLock();
        });
    // Algo por cima do preto saiu (ex.: menu de energia): tira o preto ja.
    // O popActivity chama onResume antes de tirar a tela de cima (e com fade so tira
    // no fim): tenta de novo ate ela sair.
    lockActivity->onBackOnTop = [this](LockActivity* lock) { dropLeavingLockSoon(lock, 40); };
    if (dark)
        lockActivity->setDark();
    // Preto antes de dormir: entra sem fade (o fade mostraria a HOME por baixo).
    brls::Application::pushActivity(lockActivity, dark ? brls::TransitionAnimation::NONE : brls::TransitionAnimation::FADE);
}

void HomeActivity::openSettings()
{
    // "Pedir PIN tambem ao abrir os Ajustes": confere antes de montar a tela.
    if (pin::askInSettings())
    {
        auto token = alive;
        brls::Application::pushActivity(new pin::PinPromptActivity(pin::PinPad::Mode::Check, tr("AJUSTES"),
            tr("Os Ajustes pedem o PIN"),
            [this, token](bool ok, const std::string&)
            {
                if (*token && ok)
                    openSettingsNow();
            }));
        return;
    }
    openSettingsNow();
}

void HomeActivity::openSettingsNow()
{
    SettingsContext context;
    for (const auto& game : games)
        if (game.programId)
            context.hosts.emplace_back(game.title, game.programId);
    context.isDark       = [this] { return darkTheme; };
    auto token           = alive;
    context.themeChanged = [this, token]
    {
        if (*token)
            applyThemeNow(theme::wantDark());
    };
    context.changed     = [this, token]
    {
        if (!*token)
            return;
        applyAudio(true);
        // "Capturas no destaque" pode ter mudado: reavalia o destaque atual.
        captureWanted = UINT64_MAX;
        refreshCapture();
    };
    sysapp::log("ajustes: abrindo (heap em uso %d KB)", mallinfo().uordblks / 1024);
    brls::Application::pushActivity(new SettingsActivity(std::move(context)));
    sysapp::log("ajustes: aberto");
}

void HomeActivity::applyAudio(bool interactive)
{
    // Tela no PC pelo USB (fica aqui porque Ajustes chama isto a cada mudanca).
    if (config::getBool("usb_view", false))
    {
        std::string error = usbview::start();
        if (!error.empty())
        {
            // Nao fica ligada "pela metade": desliga e avisa uma vez. Com um app
            // aberto (DBI etc.) o USB volta quando ele fechar, entao mantem.
            if (!sysapp::appRunning())
                config::setBool("usb_view", false);
            if (interactive)
                showToast(error);
        }
    }
    else
        usbview::stop();

    auto* player = brls::Application::getAudioPlayer();
    if (player)
    {
        player->setOverrideDir(theme::soundsDir());
        if (config::getBool("sounds", true))
            player->resume();
        else
            player->suspend();
    }

    bool wantMusic = config::getBool("music", false);
    if (!wantMusic)
    {
        music::stop();
        return;
    }
    if (music::playing() && !interactive)
        return;
    if (music::playing())
        return;
    std::string error = music::start(theme::file("music.wav", config::MUSIC_PATH));
    if (!error.empty() && interactive)
        showToast(error);
}

void HomeActivity::openBrowser()
{
    std::string url = config::get("last_url", "https://");
    if (!askText(tr("Endereco do site"), url, 500, url) || url.empty() || url == "https://")
        return;
    if (url.find("://") == std::string::npos)
        url = "https://" + url;
    config::set("last_url", url);
    openSite(url);
}

void HomeActivity::openSite(const std::string& url)
{
    Result rc = sysapp::openWebPage(url);
    if (R_FAILED(rc))
    {
        char text[96];
        std::snprintf(text, sizeof text, tr("Navegador indisponivel (0x%x)"), (unsigned)rc);
        showToast(text);
    }
}

void HomeActivity::openMii()
{
    Result rc = sysapp::openMiiEdit();
    if (R_FAILED(rc))
    {
        char text[96];
        std::snprintf(text, sizeof text, tr("Editor de Mii indisponivel (0x%x)"), (unsigned)rc);
        showToast(text);
    }
}

void HomeActivity::openStats()
{
    // So jogos instalados de verdade (sem homebrew, atalho ou o Equinox fixo).
    std::vector<stats::Game> list;
    for (const auto& game : games)
    {
        if (!game.programId || !game.nroPath.empty() || game.missing || game.pinned)
            continue;
        list.push_back({ game.programId, game.title, game.monogram, game.color });
    }
    auto token = alive;
    brls::Application::pushActivity(new StatsActivity(std::move(list), currentUid,
        [this, token](uint64_t programId)
        {
            if (!*token)
                return;
            for (const auto& game : games)
                if (game.programId == programId && game.nroPath.empty())
                {
                    HomeGame copy = game;
                    launch(copy);
                    return;
                }
            showToast(tr("Jogo nao encontrado"));
        }));
}

void HomeActivity::openStore(const std::string& package)
{
    // Ao fechar a loja depois de instalar/remover: rele os homebrews (selos e cartoes).
    auto token = alive;
    brls::Application::pushActivity(new StoreActivity(package, [this, token] {
        if (*token)
            reloadList(Tab::Homebrews);
    }));
}

void HomeActivity::refreshStoreSummary()
{
    if (storeRefreshed)
        return;
    storeRefreshed = true;
    // Com jogo aberto nao baixa nada (a rede e do jogo): so recalcula o resumo local.
    bool network = !sysapp::appRunning();
    auto token   = alive;
    brls::async([this, token, network] {
        bool changed = store::backgroundRefresh(network);
        if (!changed)
            return;
        brls::sync([this, token] {
            if (*token)
                reloadList(Tab::Homebrews);
        });
    });
}

void HomeActivity::showCapture(const CaptureTex& capture)
{
    if (!heroCapture)
        return;
    heroCapture->show(capture.texture, capture.tag);
    if (heroCover)
        heroCover->setVisibility(brls::Visibility::INVISIBLE);
}

void HomeActivity::hideCapture()
{
    if (heroCapture)
        heroCapture->hide();
    if (heroCover)
        heroCover->setVisibility(brls::Visibility::VISIBLE);
}

void HomeActivity::refreshCapture()
{
    uint64_t id = 0;
    if (currentTab == Tab::Games && heroNroPath.empty() && config::getBool("hero_capture", true))
        id = heroProgramId;
    if (id == captureWanted)
        return;
    captureWanted = id;
    if (captureDelay)
    {
        brls::cancelDelay(captureDelay);
        captureDelay = 0;
    }
    for (size_t i = 0; id && i < captureCache.size(); i++)
        if (captureCache[i].programId == id)
        {
            CaptureTex hit = captureCache[i];
            captureCache.erase(captureCache.begin() + i);
            captureCache.push_back(hit);
            showCapture(hit);
            return;
        }
    hideCapture();
    if (!id)
        return;
    // So carrega quando o foco para: andar pela fileira nao le o Album a cada passo.
    auto token   = alive;
    captureDelay = brls::delay(350,
        [this, token, id]
        {
            if (!*token)
                return;
            captureDelay = 0;
            if (captureWanted == id)
                loadCapture(id);
        });
}

void HomeActivity::loadCapture(uint64_t programId)
{
    if (captureBusy)
        return; // ao terminar, a leitura atual confere captureWanted de novo
    uint64_t now   = (uint64_t)std::time(nullptr);
    bool needIndex = !albumIndexTime || now < albumIndexTime || now - albumIndexTime > 120;
    AlbumShot shot;
    if (!needIndex)
    {
        auto found = albumIndex.find(programId);
        if (found == albumIndex.end())
            return; // jogo sem captura
        shot = found->second;
    }
    captureBusy = true;
    auto token  = alive;
    brls::async(
        [this, token, programId, needIndex, shot]
        {
            auto fresh = std::make_shared<std::unordered_map<uint64_t, AlbumShot>>();
            bool indexOk = false;
            AlbumShot pick = shot;
            bool have      = !needIndex;
            std::vector<unsigned char> jpeg;
            if (R_SUCCEEDED(capsaInitialize()))
            {
                if (needIndex)
                {
                    // Mais recente de cada jogo, so fotos (videos ficam de fora), console e cartao.
                    auto newer = [](const CapsAlbumFileDateTime& x, const CapsAlbumFileDateTime& y)
                    {
                        return std::tie(x.year, x.month, x.day, x.hour, x.minute, x.second, x.id)
                            > std::tie(y.year, y.month, y.day, y.hour, y.minute, y.second, y.id);
                    };
                    for (CapsAlbumStorage storage : { CapsAlbumStorage_Nand, CapsAlbumStorage_Sd })
                    {
                        u64 count = 0;
                        if (R_FAILED(capsaGetAlbumFileCount(storage, &count)) || !count)
                            continue;
                        std::vector<CapsAlbumEntry> entries(std::min<u64>(count, 20000));
                        u64 out = 0;
                        if (R_FAILED(capsaGetAlbumFileList(storage, &out, entries.data(), entries.size())))
                            continue;
                        indexOk = true;
                        for (u64 i = 0; i < out && i < entries.size(); i++)
                        {
                            const CapsAlbumEntry& entry = entries[i];
                            if (entry.file_id.content != CapsAlbumFileContents_ScreenShot || !entry.size)
                                continue;
                            auto& slot = (*fresh)[entry.file_id.application_id];
                            if (!slot.size || newer(entry.file_id.datetime, slot.file.datetime))
                            {
                                slot.file = entry.file_id;
                                slot.size = entry.size;
                            }
                        }
                    }
                    auto found = fresh->find(programId);
                    have       = found != fresh->end();
                    if (have)
                        pick = found->second;
                }
                // Uma foto do Album tem poucas centenas de KB; acima de 8 MB algo esta errado.
                if (have && pick.size && pick.size <= 8 * 1024 * 1024)
                {
                    jpeg.resize(pick.size);
                    u64 got = 0;
                    if (R_SUCCEEDED(capsaLoadAlbumFile(&pick.file, &got, jpeg.data(), jpeg.size())) && got)
                        jpeg.resize(std::min<u64>(got, jpeg.size()));
                    else
                        jpeg.clear();
                }
                capsaExit();
            }

            int width = 0, height = 0;
            unsigned char* data = nullptr;
            if (!jpeg.empty())
                data = stbi_load_from_memory(jpeg.data(), (int)jpeg.size(), &width, &height, nullptr, 4);
            std::vector<unsigned char>().swap(jpeg);
            std::shared_ptr<unsigned char> pixels(data, [](unsigned char* p) { if (p) stbi_image_free(p); });
            // 1280x720 -> 640x360: a imagem ocupa 820 px e fica coberta pelo degrade.
            int smallW = 0, smallH = 0;
            if (unsigned char* small = shrinkRGBA(data, width, height, 640, smallW, smallH))
            {
                pixels.reset(small, [](unsigned char* p) { std::free(p); });
                width  = smallW;
                height = smallH;
            }
            if (!pixels)
                width = height = 0;
            CapsAlbumFileDateTime when = pick.file.datetime;
            brls::sync(
                [this, token, programId, needIndex, indexOk, fresh, pixels, width, height, when]
                {
                    if (!*token)
                        return;
                    captureBusy = false;
                    // Album fora do ar: indice vazio, tenta de novo daqui a 2 minutos.
                    if (needIndex)
                    {
                        albumIndex     = indexOk ? std::move(*fresh) : std::unordered_map<uint64_t, AlbumShot>();
                        albumIndexTime = (uint64_t)std::time(nullptr);
                    }
                    if (pixels && width > 0 && height > 0)
                    {
                        int texture = nvgCreateImageRGBA(brls::Application::getNVGContext(), width, height, 0, pixels.get());
                        if (texture)
                        {
                            static const char* MONTHS_PT[12] = { "JAN", "FEV", "MAR", "ABR", "MAI", "JUN", "JUL", "AGO", "SET", "OUT", "NOV", "DEZ" };
                            static const char* MONTHS_EN[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
                            int month = std::clamp((int)when.month, 1, 12) - 1;
                            std::time_t nowTime = std::time(nullptr);
                            std::tm local {};
                            localtime_r(&nowTime, &local);
                            char date[32];
                            if (i18n::english())
                                std::snprintf(date, sizeof date, "%s %d", MONTHS_EN[month], (int)when.day);
                            else
                                std::snprintf(date, sizeof date, "%d %s", (int)when.day, MONTHS_PT[month]);
                            std::string tag = upper(tr("Captura")) + " \xC2\xB7 " + date;
                            if ((int)when.year != local.tm_year + 1900)
                                tag += " " + std::to_string((int)when.year);
                            captureCache.push_back({ programId, texture, tag });
                            if (captureCache.size() > 3)
                            {
                                CaptureTex old = captureCache.front();
                                captureCache.erase(captureCache.begin());
                                if (heroCapture && old.programId == captureWanted)
                                    heroCapture->hide();
                                nvgDeleteImage(brls::Application::getNVGContext(), old.texture);
                            }
                        }
                    }
                    // O foco pode ter mudado durante a leitura.
                    uint64_t want = captureWanted;
                    if (!want)
                        return;
                    for (const auto& capture : captureCache)
                        if (capture.programId == want)
                        {
                            showCapture(capture);
                            return;
                        }
                    if (want != programId)
                        loadCapture(want);
                });
        });
}

void HomeActivity::reloadRow()
{
    if (currentTab == Tab::System)
        return;
    // Pasta, Opcoes ou dialogo por cima guardam indices e texturas da lista
    // antiga: fecha tudo antes de recarregar.
    // A leitura roda em segundo plano (reloadList); a fileira so e trocada quando
    // ela chega, reaproveitando as capas de quem nao mudou.
    closeOverlays(
        [this]
        {
            if (currentTab == Tab::System)
                return;
            reloadList(currentTab);
        });
}

void HomeActivity::removeGame(uint64_t programId, const std::string& title, bool completely)
{
    // Jogo aberto (ou ainda fechando): apaga so depois que o processo sumiu, sem
    // travar a tela enquanto ele salva e sai.
    if (programId == sysapp::runningProgramId() || programId == sysapp::closingProgramId())
    {
        bool wasRunning = programId == sysapp::runningProgramId();
        showToast(i18n::format(tr("Fechando %s..."), title.c_str()));
        auto token = alive;
        sysapp::closeApplicationAsync(
            [this, token, programId, title, completely, wasRunning](bool gone)
            {
                if (!*token)
                    return;
                if (wasRunning)
                    onAppGone();
                // Processo ainda vivo depois do terminate: apagar agora corromperia o jogo.
                if (!gone)
                {
                    showToast(i18n::format(tr("Nao foi possivel fechar %s; tente de novo"), title.c_str()));
                    return;
                }
                deleteGame(programId, title, completely);
            });
        refreshYHint();
        return;
    }
    deleteGame(programId, title, completely);
}

void HomeActivity::deleteGame(uint64_t programId, const std::string& title, bool completely)
{
    Result rc = completely ? nsDeleteApplicationCompletely(programId) : nsDeleteApplicationEntity(programId);
    if (R_FAILED(rc))
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, tr(completely ? "Falha ao apagar %s (0x%x)" : "Falha ao arquivar %s (0x%x)"),
            title.c_str(), (unsigned)rc);
        showToast(msg);
        return;
    }
    reloadRow();
    showToast(i18n::format(tr(completely ? "%s apagado" : "%s arquivado"), title.c_str()));
}

void HomeActivity::removeHomebrew(const std::string& path, const std::string& title)
{
    if (path.find("switch-home") != std::string::npos)
    {
        showToast("O proprio Switch Home nao pode ser apagado daqui");
        return;
    }
    if (std::remove(path.c_str()) != 0)
    {
        showToast(i18n::format(tr("Falha ao apagar %s"), title.c_str()));
        return;
    }
    reloadRow();
    showToast(i18n::format(tr("%s apagado"), title.c_str()));
}

void HomeActivity::addShortcut(shortcuts::Shortcut shortcut)
{
    if (!shortcuts::add(shortcut))
    {
        showToast("Nao foi possivel gravar o shortcuts.ini");
        return;
    }
    reloadRow();
    showToast(i18n::format(tr("Atalho %s criado"), shortcut.name.c_str()));
}

void HomeActivity::deleteShortcut(const HomeGame& shortcut)
{
    if (!shortcuts::remove(shortcut.shortcutId))
    {
        showToast("Nao foi possivel apagar o atalho");
        return;
    }
    // Tira o favorito e a pasta (o id nao se repete, mas nao deixa lixo no config).
    std::string key = keyFor(shortcut);
    setFavorite(Tab::Homebrews, key, false);
    setFolder(Tab::Homebrews, key, "");
    reloadRow();
    showToast(i18n::format(tr("Atalho %s apagado"), shortcut.title.c_str()));
}

void HomeActivity::startVerify(uint64_t programId, const std::string& title)
{
    if (verifyRunning)
    {
        showToast("Ja existe uma verificacao em andamento");
        return;
    }
    if (R_FAILED(nsInitialize()))
    {
        showToast("Verificacao indisponivel agora");
        return;
    }
    const size_t size = 0x100000; // mesmo tamanho que o qlaunch usa
    verifyBuffer      = memalign(0x1000, size);
    if (!verifyBuffer)
    {
        nsExit();
        showToast("Sem memoria para verificar");
        return;
    }
    Result rc = nsRequestVerifyApplication(&verifyAsync, programId, 0x7, verifyBuffer, size);
    if (R_FAILED(rc))
    {
        std::free(verifyBuffer);
        verifyBuffer = nullptr;
        nsExit();
        char msg[96];
        std::snprintf(msg, sizeof msg, tr("Falha ao verificar (0x%x)"), (unsigned)rc);
        showToast(msg);
        return;
    }
    verifyRunning = true;
    verifyTitle   = title;
    showToast(i18n::format(tr("Verificando %s..."), title.c_str()));
    verifyDelay = brls::delay(500, [this] { pollVerify(); });
}

void HomeActivity::pollVerify()
{
    verifyDelay = 0;
    if (!verifyRunning)
        return;

    if (R_FAILED(nsProgressAsyncResultWait(&verifyAsync, 0)))
    {
        // Ainda rodando: mostra o progresso e confere de novo.
        NsSystemUpdateProgress progress = {};
        if (R_SUCCEEDED(nsProgressAsyncResultGetProgress(&verifyAsync, &progress, sizeof progress)) && progress.total_size > 0)
        {
            char msg[160];
            std::snprintf(msg, sizeof msg, tr("Verificando %s: %d%%"), verifyTitle.c_str(),
                (int)std::min<s64>(100, progress.current_size * 100 / progress.total_size));
            showToast(msg);
        }
        verifyDelay = brls::delay(500, [this] { pollVerify(); });
        return;
    }

    Result rc     = nsProgressAsyncResultGet(&verifyAsync);
    Result detail = nsProgressAsyncResultGetDetailResult(&verifyAsync);
    nsProgressAsyncResultClose(&verifyAsync);
    std::free(verifyBuffer);
    verifyBuffer  = nullptr;
    verifyRunning = false;
    nsExit();

    if (R_SUCCEEDED(rc) && R_SUCCEEDED(detail))
        showToast(i18n::format(tr("Nenhum dado corrompido em %s"), verifyTitle.c_str()));
    else
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, tr("Dados corrompidos em %s (0x%x)"), verifyTitle.c_str(),
            (unsigned)(R_FAILED(rc) ? rc : detail));
        showToast(msg);
    }
}

// ------------------------------------------------------------ usuario e celular

void HomeActivity::openUserMenu()
{
    const bool known     = accountUidIsValid(&currentUid);
    const std::string id = known ? profile::idOf(currentUid) : std::string();
    const bool custom    = known && (!profile::customName(id).empty() || profile::hasCustomPhoto(id));

    // Nome e foto valem so no Switch Home (a conta do console nao muda).
    std::vector<std::string> options = { tr("Trocar perfil") };
    if (known)
    {
        options.push_back(tr("Trocar nome"));
        options.push_back(tr("Trocar foto pelo celular"));
    }
    if (custom)
        options.push_back(tr("Usar nome e foto da conta"));

    auto token = alive;
    chooseOption("Usuario", options, -1,
        [this, token, id](int index)
        {
            if (!*token)
                return;
            if (index == 0)
                openUserSelector();
            else if (index == 1)
            {
                std::string text;
                if (!askText("Nome no Switch Home", profileName, (int)profile::NAME_MAX_CHARS, text))
                    return;
                std::string saved = profile::setCustomName(id, text);
                reloadProfile();
                showToast(saved.empty() ? "Nome da conta de volta." : "Nome atualizado.");
            }
            else if (index == 2)
                openPhoneLink();
            else if (index == 3)
            {
                profile::setCustomName(id, "");
                profile::removeCustomPhoto(id);
                reloadProfile();
                showToast("Nome e foto da conta de volta.");
            }
        });
}

namespace
{
// QR code desenhado em modulos (cor fixa escura sobre cartao branco nos dois temas,
// com margem de 4 modulos para a camera achar o codigo).
class QrView : public brls::View
{
  public:
    QrView() { setDimensions(300, 300); }

    void setText(const std::string& text)
    {
        modules.clear();
        size = 0;
        std::vector<uint8_t> qr(qrcodegen_BUFFER_LEN_MAX), temp(qrcodegen_BUFFER_LEN_MAX);
        if (!qrcodegen_encodeText(text.c_str(), temp.data(), qr.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
            return;
        size = qrcodegen_getSize(qr.data());
        modules.resize((size_t)size * size);
        for (int row = 0; row < size; row++)
            for (int col = 0; col < size; col++)
                modules[(size_t)row * size + col] = qrcodegen_getModule(qr.data(), col, row);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 14);
        nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
        nvgFill(vg);
        if (size <= 0)
            return;
        const float cell = std::floor(std::min(width, height) / (float)(size + 8));
        const float left = x + std::floor((width - cell * size) / 2);
        const float top  = y + std::floor((height - cell * size) / 2);
        nvgBeginPath(vg);
        for (int row = 0; row < size; row++)
            for (int col = 0; col < size; col++)
                if (modules[(size_t)row * size + col])
                    nvgRect(vg, left + col * cell, top + row * cell, cell, cell);
        nvgFillColor(vg, a(nvgRGB(0x1d, 0x1a, 0x14)));
        nvgFill(vg);
    }

  private:
    std::vector<bool> modules;
    int size = 0;
};

// Some junto com a tela do QR (B, HOME ou outra tela por cima fechando tudo):
// marca a tela como fechada e manda o servidor parar.
class PhoneServerGuard : public brls::View
{
  public:
    explicit PhoneServerGuard(std::shared_ptr<bool> flag)
        : flag(std::move(flag))
    {
        setDimensions(0, 0);
    }
    ~PhoneServerGuard() override
    {
        *flag = false;
        remote::stop();
    }
    void draw(NVGcontext*, float, float, float, float, brls::Style, brls::FrameContext*) override { }

  private:
    std::shared_ptr<bool> flag;
};

struct PhoneScreen
{
    std::shared_ptr<bool> open = std::make_shared<bool>(true);
    std::string pin;
    std::string address;
    int tries                = 0;
    QrView* qr               = nullptr;
    brls::Label* addrLabel   = nullptr;
    brls::Label* pinLabel    = nullptr;
    brls::Label* statusLabel = nullptr;

    void showCode()
    {
        pinLabel->setText(pin);
        addrLabel->setText(address.empty() ? std::string("...") : address);
        if (!address.empty())
            qr->setText("http://" + address + "/?pin=" + pin);
    }
    void status(const std::string& text, bool strong = false)
    {
        statusLabel->setText(text);
        statusLabel->setTextColor(strong ? INK : MUTED);
    }
};

// O servidor anterior pode ainda estar fechando (ate ~5 s): tenta de novo a cada 0,5 s.
void startPhoneServer(std::shared_ptr<PhoneScreen> screen, remote::Events events)
{
    if (!*screen->open)
        return;
    if (remote::start(screen->pin, events))
        return;
    if (++screen->tries > 30)
    {
        screen->status(tr("Nao foi possivel abrir a conexao."), true);
        return;
    }
    brls::delay(500, [screen, events] { startPhoneServer(screen, events); });
}
} // namespace

void HomeActivity::openPhoneLink()
{
    auto screen = std::make_shared<PhoneScreen>();
    screen->pin = remote::makePin();

    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    // Sem botoes: o proprio painel fica com o foco (sem moldura) e recebe B e X.
    auto* sheet = new brls::Box(brls::Axis::ROW);
    sheet->setWidth(900);
    sheet->setPadding(30, 30, 30, 30);
    sheet->setCornerRadius(18);
    sheet->setBackgroundColor(SURFACE);
    sheet->setFocusable(true);
    sheet->setHideHighlight(true);

    screen->qr = new QrView();
    sheet->addView(screen->qr);

    const float SIDE = 900 - 60 - 300 - 34; // 506
    auto* side = new brls::Box(brls::Axis::COLUMN);
    side->setWidth(SIDE);
    side->setMarginLeft(34);
    side->addView(makeLabel(spaced(tr("SISTEMA")), TEXT_BOLD, 16, MUTED));
    auto* title = makeLabel(tr("Abrir no celular"), DISPLAY_BOLD, 40, INK);
    title->setMarginTop(4);
    side->addView(title);

    const char* steps[] = { "Aponte a camera do celular para o codigo", "A pagina abre ja conectada, sem digitar o PIN",
        "Mude o que quiser. O Switch aplica na hora" };
    for (int i = 0; i < 3; i++)
    {
        auto* step = new brls::Box(brls::Axis::ROW);
        step->setMarginTop(12);
        step->setAlignItems(brls::AlignItems::FLEX_START);
        auto* num = new brls::Box(brls::Axis::COLUMN);
        num->setDimensions(28, 28);
        num->setCornerRadius(14);
        num->setBackgroundColor(INK);
        num->setAlignItems(brls::AlignItems::CENTER);
        num->setJustifyContent(brls::JustifyContent::CENTER);
        num->addView(makeLabel(std::to_string(i + 1), TEXT_BOLD, 15, SURFACE));
        step->addView(num);
        auto* text = makeLabel(tr(steps[i]), TEXT, 19, INK);
        text->setWidth(SIDE - 40);
        text->setMarginLeft(12);
        step->addView(text);
        side->addView(step);
    }

    auto* addr = new brls::Box(brls::Axis::ROW);
    addr->setMarginTop(18);
    addr->setPadding(12, 16, 12, 16);
    addr->setCornerRadius(12);
    addr->setBackgroundColor(CREAM);
    addr->setAlignItems(brls::AlignItems::CENTER);
    addr->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    screen->addrLabel = makeLabel("...", TEXT_BOLD, 21, INK);
    addr->addView(screen->addrLabel);
    auto* pinBox = new brls::Box(brls::Axis::ROW);
    pinBox->setAlignItems(brls::AlignItems::CENTER);
    pinBox->addView(makeLabel(spaced("PIN"), TEXT_BOLD, 15, MUTED));
    screen->pinLabel = makeLabel(screen->pin, TEXT_BOLD, 24, INK);
    screen->pinLabel->setMarginLeft(8);
    pinBox->addView(screen->pinLabel);
    addr->addView(pinBox);
    side->addView(addr);

    screen->statusLabel = makeLabel(tr("Preparando a rede..."), TEXT, 16, MUTED);
    screen->statusLabel->setWidth(SIDE);
    screen->statusLabel->setMarginTop(12);
    side->addView(screen->statusLabel);

    side->addView(new brls::Padding());
    auto* hints = new brls::Box(brls::Axis::ROW);
    hints->setMarginTop(14);
    hints->addView(makeHint("B", tr("Fechar")));
    hints->addView(makeHint("X", tr("Novo PIN")));
    side->addView(hints);
    sheet->addView(side);
    sheet->addView(new PhoneServerGuard(screen->open));
    backdrop->addView(sheet);

    // Avisos do servidor chegam na thread dele: tudo volta para a interface antes.
    auto token = alive;
    auto onUi  = [token, screen](std::function<void()> work)
    {
        brls::sync([token, screen, work]
        {
            if (*token && *screen->open)
                work();
        });
    };
    remote::Events events;
    events.ready = [screen, onUi](const std::string& address)
    {
        onUi([screen, address]
        {
            screen->address = address;
            screen->showCode();
            screen->status(tr("Celular e Switch na mesma rede Wi-Fi. Deixe esta tela aberta."));
        });
    };
    events.failed = [screen, onUi](const std::string& error) { onUi([screen, error] { screen->status(tr(error), true); }); };
    events.connected = [screen, onUi] { onUi([screen] { screen->status(tr("Celular conectado."), true); }); };
    events.profileChanged = [this, screen, onUi](const std::string& id, const std::string& what)
    {
        onUi([this, screen, id, what]
        {
            bool current = accountUidIsValid(&currentUid) && profile::idOf(currentUid) == id;
            if (current)
                reloadProfile();
            if (what == "reset")
                screen->status(tr("Nome e foto da conta de volta."), true);
            else if (what == "photo")
                screen->status(current ? i18n::format(tr("Foto recebida do celular. Ja esta no perfil de %s."), profileName.c_str())
                                       : std::string(tr("Foto recebida do celular.")),
                    true);
            else
                screen->status(tr("Nome atualizado."), true);
        });
    };
    events.themeChanged = [this, screen, onUi]
    {
        onUi([this, screen]
        {
            applyThemeNow(theme::wantDark());
            screen->status(tr("Tema atualizado pelo celular."), true);
        });
    };

    sheet->registerAction(tr("Fechar"), brls::BUTTON_B,
        [](brls::View*)
        {
            remote::stop();
            brls::Application::popActivity();
            return true;
        });
    sheet->registerAction(tr("Novo PIN"), brls::BUTTON_X,
        [screen, events](brls::View*)
        {
            screen->pin = remote::makePin();
            remote::setPin(screen->pin);
            screen->showCode();
            screen->status(tr("PIN novo. Leia o codigo de novo no celular."), true);
            // Servidor no ar: nada muda. Parou (PIN errado demais): sobe de novo assim que fechar.
            screen->tries = 0;
            startPhoneServer(screen, events);
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(sheet);
    startPhoneServer(screen, events);
}
