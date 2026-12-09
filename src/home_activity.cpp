// Home do Switch Home: lista real de jogos (ns), homebrews (.nro) e abas.

#include "home_activity.hpp"
#include "config.hpp"
#include "greeny.hpp"
#include "lock_activity.hpp"
#include "music.hpp"
#include "background_activity.hpp"
#include "performance_activity.hpp"
#include "settings_activity.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "usb_view.hpp"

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
#include <sys/stat.h>
#include <switch.h>
#include <switch/applets/hid_la.h>
#include <switch/applets/psel.h>

using namespace ui;

namespace
{

// Cor do selo de conquistas do Greeny no destaque.
const NVGcolor GREENY_GREEN = nvgRGB(0x2f, 0x9a, 0x3c);

// Capa personalizada: sdmc:/switch/switch-home/icons/<ID do jogo>.jpg|.png
// ou <nome do .nro sem extensao>.jpg|.png para homebrews.
std::string customIconPath(const HomeGame& game)
{
    std::string key;
    if (!game.nroPath.empty())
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

    void onFocusGained() override
    {
        brls::Box::onFocusGained();
        animateTo(COVER_BIG);
    }

    void onFocusLost() override
    {
        brls::Box::onFocusLost();
        animateTo(COVER_SMALL);
    }

    brls::View* image = nullptr;

    // Abrindo este item: escurece a capa e desenha um circulo girando por cima.
    static inline CoverBox* loading = nullptr;

    // O que esta capa abre (para marcar o jogo/homebrew suspenso).
    uint64_t programId = 0;
    std::string nroPath;

    bool isRunning() const
    {
        if (programId)
            return programId == sysapp::runningProgramId();
        return !nroPath.empty() && nroPath == sysapp::runningHomebrew();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        if (loading != this)
        {
            if (isRunning())
                drawRunningBadge(vg, x, y, width, height);
            return;
        }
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
        const char* text = "ABERTO";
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

// Le icone e NACP (nome, autor, versao) de dentro de um .nro.
void readNroAssets(HomeGame& game)
{
    FILE* file = std::fopen(game.nroPath.c_str(), "rb");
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
                    if (entry && entry->name[0] != '\0')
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
    darkTheme = theme::apply(readDarkTheme());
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
    loadGames();
    loadHomebrews();
    loadProfile();

    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setBackgroundColor(CREAM);
    root->setGrow(1);

    // Imagem de fundo opcional do cartao, com um veu da cor do tema para o texto continuar legivel.
    // Um pacote de tema com background.jpg sempre mostra o proprio fundo.
    std::string background = theme::file("background.jpg", "");
    if (background.empty() && config::getBool("background", false) && config::exists(config::BACKGROUND_PATH))
        background = config::BACKGROUND_PATH;
    if (!background.empty() && imageFits(background, 1920, 1080))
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
    profileLabel = makeLabel(profileName.empty() ? "Usuario" : profileName, TEXT_BOLD, 22, INK);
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
    clockLabel = makeLabel("--:--", DISPLAY_BOLD, 54, INK);
    clockLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dateLabel = makeLabel("", TEXT_BOLD, 18, MUTED);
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

    heroEyebrow = makeLabel("JOGO SELECIONADO", TEXT_BOLD, 16, MUTED);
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
        chip.label = makeLabel("", TEXT_BOLD, 13, MUTED);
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
        chip.fill->setBackgroundColor(GREENY_GREEN);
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
    hints->setAlignItems(brls::AlignItems::CENTER);
    hints->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* hintsLeft = new brls::Box(brls::Axis::ROW);
    hintsLeft->setAlignItems(brls::AlignItems::CENTER);
    // Icones de botao desenhados (ButtonIcon): A, L, R, Y.
    hintsLeft->addView(makeHint("A", "Abrir"));
    hintsLeft->addView(makeHint("+", "Opcoes"));
    hintsLeft->addView(makeHint("-", "Painel"));
    hintsLeft->addView(makeHint("L R", "Trocar aba"));
    hintsLeft->addView(makeHint("ZL ZR", "Mover"));
    auto* yHint = makeHint("Y", "Sistema");
    yHintLabel  = dynamic_cast<brls::Label*>(yHint->getChildren().back());
    hintsLeft->addView(yHint);

    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);
    hintsRight->addView(makeLabel(std::string("Switch Home ") + updater::currentVersion(), TEXT_BOLD, 14, MUTED));

    // Abrindo um app: a faixa troca as dicas por "Abrindo X" e uma barra correndo.
    launchStatus = new brls::Box(brls::Axis::ROW);
    launchStatus->setGrow(1);
    launchStatus->setAlignItems(brls::AlignItems::CENTER);
    launchStatus->setVisibility(brls::Visibility::GONE);
    launchLabel = makeLabel("", TEXT_BOLD, 22, INK);
    launchStatus->addView(launchLabel);
    auto* launchNote = makeLabel("pode levar alguns segundos", TEXT, 18, MUTED);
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
                return false;
            switchTab(Tab::Games);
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
        empty.title    = "Vazio";
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
    updateClock();

    sysapp::Callbacks callbacks;
    callbacks.toast     = [this](const std::string& text) { showToast(text); };
    callbacks.powerMenu = [this] { openPowerMenu(); };
    callbacks.shown = [this]
    {
        dropLeavingLock();
        endLaunch();
        refreshYHint();
        runningToFront();
    };
    callbacks.appClosed = [this]
    {
        dropLeavingLock();
        endLaunch();
        onAppGone();
    };
    callbacks.woke = [this](bool wasInApp)
    {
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
    callbacks.recordsChanged = [this] { gamesDirty = true; };
    callbacks.gameCardFailed = [this](Result rc)
    {
        char text[80];
        std::snprintf(text, sizeof text, "Nao foi possivel ler o cartucho (0x%x)", (unsigned)rc);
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

    // Confere atualizacao em silencio depois que a rede subir.
    auto token = alive;
    brls::delay(6000, [this, token] {
        if (*token)
            checkUpdate(false);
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
        updateValue->setText("verificando...");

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
            updateValue->setText("versao " + current);
        if (interactive)
            showToast(release.error);
        return;
    }

    if (!updater::isNewer(release.version, current))
    {
        if (updateValue)
            updateValue->setText("versao " + current);
        if (interactive)
            showToast("Voce ja tem a versao mais nova (" + current + ")");
        return;
    }

    pendingUpdate = release;
    if (updateValue)
        updateValue->setText("nova: " + release.version);
    if (!interactive)
    {
        showToast("Versao " + release.version + " disponivel em Sistema > Atualizar");
        return;
    }
    if (!runningAsHome())
    {
        showToast("Versao " + release.version + " disponivel. O OTA so instala no HOME instalado.");
        return;
    }
    confirmAction("Atualizar para " + release.version + "?",
        "Versao instalada: " + current + ". O Switch Home baixa a nova versao do GitHub, "
        "guarda a atual em exefs.nsp.bak e reinicia o console.",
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
                std::string text = "baixando " + std::to_string(percent) + "%";
                if (updateValue)
                    updateValue->setText(text);
                showToast("Baixando atualizacao... " + std::to_string(percent) + "%");
            });
        });
        brls::sync([this, token, release, error] {
            if (!*token)
                return;
            updateBusy = false;
            if (!error.empty())
            {
                if (updateValue)
                    updateValue->setText("nova: " + release.version);
                showToast(error);
                return;
            }
            if (updateValue)
                updateValue->setText("instalada: " + release.version);
            showToast("Versao " + release.version + " instalada. Reiniciando...");
            brls::delay(2500, [this, token] {
                if (*token)
                    doReboot();
            });
        });
    });
}

void HomeActivity::showToast(const std::string& message)
{
    if (!toastBox || !toastLabel)
        return;
    toastLabel->setText(message);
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
    auto* label = makeLabel(text, DISPLAY_BOLD, 32, active ? INK : MUTED);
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
    cover->setCornerRadius(10);
    cover->setBackgroundColor(game.color);
    cover->setClipsToBounds(true);
    cover->setAlignItems(brls::AlignItems::CENTER);
    cover->setJustifyContent(brls::JustifyContent::CENTER);
    cover->setFocusable(true);
    cover->setHighlightPadding(4);
    cover->setHighlightCornerRadius(13);
    cover->setHideHighlightBackground(true);

    int texture = textureFor(listFor(tab)[index]);
    if (!texture)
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
    if (movable)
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
    auto* label = makeLabel(text, TEXT, 20, INK);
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

    // Itens de uma pasta viram um unico cartao, na posicao do primeiro deles.
    const auto& list = listFor(tab);
    std::vector<std::string> shown;
    for (size_t i = 0; i < list.size(); i++)
    {
        std::string folder = folderOf(tab, keyFor(list[i]));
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
        row.box->addView(makeLabel(tab == Tab::Games ? "Nenhum jogo instalado." : "Nenhum .nro em sdmc:/switch.",
            TEXT, 20, MUTED));
    }
    row.box->setDefaultFocusedIndex(0);
}

void HomeActivity::switchTab(Tab tab)
{
    if (tab == currentTab)
        return;

    bool forward = (int)tab > (int)currentTab;
    currentTab   = tab;
    refreshYHint();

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
        empty.title    = "Vazio";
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

void HomeActivity::ensureSize(const HomeGame& game)
{
    if (game.sizeKnown || game.programId == 0 || !nsReady)
        return;
    game.sizeKnown = true;
    // Tamanho ocupado: 4 entradas {storage, pad[7], app, patch, aoc}.
    NsApplicationOccupiedSize occupied = {};
    if (R_SUCCEEDED(nsCalculateApplicationOccupiedSize(game.programId, &occupied)))
    {
        uint64_t total = 0;
        for (int e = 0; e < 4; e++)
        {
            const u64* sizes = (const u64*)(occupied.unk_x0 + e * 0x20 + 8);
            total += sizes[0] + sizes[1] + sizes[2];
        }
        game.sizeBytes = total;
    }
}

void HomeActivity::updateHero(const HomeGame& game)
{
    ensureSize(game);
    if (heroEyebrow)
    {
        if ((game.programId && game.programId == sysapp::runningProgramId())
            || (!game.nroPath.empty() && game.nroPath == sysapp::runningHomebrew()))
            heroEyebrow->setText("EM EXECUCAO  -  A VOLTA PARA O JOGO");
        else
            heroEyebrow->setText(currentTab == Tab::Games ? "JOGO SELECIONADO" : "HOMEBREW SELECIONADO");
    }
    if (heroCover)
        heroCover->setBackgroundColor(game.color);
    if (heroMono)
        heroMono->setText(game.monogram);
    if (heroTitle)
        heroTitle->setText(upper(game.title));
    if (heroStudio)
        heroStudio->setText(game.studio);

    std::pair<const char*, std::string> info[4];
    int count = 0;
    if (!game.version.empty())
        info[count++] = { "VERSAO", game.version };
    if (game.sizeBytes > 0)
        info[count++] = { "TAMANHO", formatSize(game.sizeBytes) };
    if (game.playMinutes > 0)
        info[count++] = { "TEMPO DE JOGO", formatPlaytime(game.playMinutes) };
    // Conquistas do Greeny (opcional): vazio se desligado ou o jogo nao tem.
    greeny::Summary achievements = greeny::summary(game.nroPath.empty() ? game.programId : 0);
    int greenyChip               = -1;
    if (achievements.any() && count < 4)
        greenyChip = count, info[count++] = { "CONQUISTAS GREENY",
            std::to_string(achievements.unlocked) + "/" + std::to_string(achievements.total) + "  \xC2\xB7  "
                + std::to_string(achievements.points) + " pts" };
    if (game.lastPlayed > 0 && count < 4)
        info[count++] = { "ULTIMA VEZ", formatDate(game.lastPlayed) };
    if (!game.nroPath.empty() && count < 3)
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
            chip.label->setText(info[i].first);
            chip.value->setText(info[i].second);
            chip.box->setVisibility(brls::Visibility::VISIBLE);
            bool isGreeny = i == greenyChip;
            chip.label->setTextColor(isGreeny ? GREENY_GREEN : MUTED);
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

void HomeActivity::launch(const HomeGame& game)
{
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
            std::snprintf(msg, sizeof msg, "Falha ao voltar ao jogo (0x%x)", (unsigned)rc);
            showToast(msg);
        }
        return;
    }

    uint64_t id       = game.programId;
    std::string title = game.title;
    if (sysapp::appRunning())
    {
        std::string current = runningTitle();
        confirmAction("Fechar " + current + "?", "Para abrir " + title + ", " + current
                + " sera fechado. O progresso que nao foi salvo sera perdido.",
            "Fechar e abrir", false, [this, id, title] { startGame(id, title); });
        return;
    }
    startGame(id, title);
}

void HomeActivity::startGame(uint64_t programId, const std::string& title)
{
    AccountUid uid = currentUid;
    beginLaunch(
        title,
        // Criar os saves e lento (ns + fs): roda fora da thread da tela.
        [programId, uid] { sysapp::prepareLaunch(programId, accountUidIsValid(&uid) ? &uid : nullptr); },
        [this, programId, title, uid]
        {
            Result rc = sysapp::launchApplication(programId, accountUidIsValid(&uid) ? &uid : nullptr);
            if (R_FAILED(rc))
            {
                endLaunch();
                char msg[160];
                std::snprintf(msg, sizeof msg, "Falha ao abrir %s (0x%x)", title.c_str(), (unsigned)rc);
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
    launchLabel->setText("Abrindo " + title);
    hintsLeftBox->setVisibility(brls::Visibility::GONE);
    hintsRightBox->setVisibility(brls::Visibility::GONE);
    launchStatus->setVisibility(brls::Visibility::VISIBLE);
    setLaunchDim(true);

    // Dois passos rodam juntos: a animacao minima (para o "Abrindo" ser visto) e o
    // preparo fora da thread da tela. Quando os dois acabam, a tela escurece e o app abre.
    launchSteps = prepare ? 2 : 1;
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
    // Rodando como .nro pelo hbmenu: pede para o hbloader carregar o .nro escolhido.
    if (envHasNextLoad())
    {
        if (R_FAILED(envSetNextLoad(game.nroPath.c_str(), game.nroPath.c_str())))
        {
            showToast("Falha ao preparar " + game.title);
            return;
        }
        brls::Application::quit();
        return;
    }

    // Mesmo homebrew em segundo plano: so volta para ele.
    if (sysapp::isHome() && game.nroPath == sysapp::runningHomebrew())
    {
        sysapp::resumeApplication();
        return;
    }

    std::string path  = game.nroPath;
    std::string title = game.title;
    if (sysapp::isHome() && sysapp::appRunning())
    {
        std::string current = runningTitle();
        confirmAction("Fechar " + current + "?", "Para abrir " + title + ", " + current
                + " sera fechado. O progresso que nao foi salvo sera perdido.",
            "Fechar e abrir", false, [this, path, title] { startHomebrew(path, title); });
        return;
    }
    startHomebrew(path, title);
}

std::string HomeActivity::runningTitle() const
{
    std::string nro = sysapp::runningHomebrew();
    uint64_t id     = sysapp::runningProgramId();
    for (const auto& other : nro.empty() ? games : homebrews)
        if (nro.empty() ? other.programId == id : other.nroPath == nro)
            return other.title;
    return nro.empty() ? "o jogo aberto" : "o homebrew aberto";
}

void HomeActivity::startHomebrew(const std::string& path, const std::string& title)
{
    beginLaunch(title, nullptr, [this, path, title] { runHomebrew(path, title); });
}

void HomeActivity::runHomebrew(const std::string& path, const std::string& title)
{
    // Como HOME: abre o .nro com o carregador proprio (loader/) no lugar de um jogo
    // instalado, igual uLaunch, para ter a memoria toda. O jogo usado e o primeiro
    // da lista; sem jogo instalado (ou se falhar) abre no lugar do Album.
    // Homebrew como DBI/Goldleaf/nxlink precisa do USB: solta enquanto ele roda.
    usbview::stop();
    uint64_t host = hostGame();
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotFound);
    if (host)
        rc = sysapp::launchHomebrewAsApplication(path, host, accountUidIsValid(&currentUid) ? &currentUid : nullptr);
    if (R_SUCCEEDED(rc))
        return;
    Result rcApplet = sysapp::launchHomebrew(path);
    if (R_FAILED(rcApplet))
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "Falha ao abrir %s (0x%x / 0x%x)", title.c_str(), (unsigned)rc, (unsigned)rcApplet);
        endLaunch();
        showToast(msg);
        if (config::getBool("usb_view", false))
            usbview::start(); // nada abriu: devolve o USB para a tela no PC
    }
    else if (host)
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "Aberto com pouca memoria (modo jogo falhou: 0x%x)", (unsigned)rc);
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

void HomeActivity::loadGames()
{
    freeTextures(games);
    games.clear();
    if (!nsReady)
        return;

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

                games.push_back(std::move(game));
            }
            if (count < 32)
                break;
        }
        std::free(control);
    }
    if (pdmReady)
        pdmqryExit();

    std::sort(games.begin(), games.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });
    applyOrder(Tab::Games);
}

void HomeActivity::loadHomebrews()
{
    freeTextures(homebrews);
    homebrews.clear();
    scanHomebrewDir("sdmc:/switch", 2);
    std::sort(homebrews.begin(), homebrews.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });
    applyOrder(Tab::Homebrews);
}

void HomeActivity::scanHomebrewDir(const std::string& dir, int depth)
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
                scanHomebrewDir(dir + "/" + name, depth - 1);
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
        homebrews.push_back(std::move(game));
    }

    closedir(handle);
}

void HomeActivity::updateClock()
{
    std::time_t now = std::time(nullptr);
    std::tm local {};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif

    char timeText[16];
    std::strftime(timeText, sizeof timeText, "%H:%M", &local);
    if (clockLabel)
        clockLabel->setText(timeText);

    static const char* weekdays[] = { "dom", "seg", "ter", "qua", "qui", "sex", "sab" };
    static const char* months[]   = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
    char dateText[64];
    std::snprintf(dateText, sizeof dateText, "%s, %d de %s", weekdays[local.tm_wday], local.tm_mday, months[local.tm_mon]);
    if (dateLabel)
        dateLabel->setText(dateText);

    if ((clockTick++ % 15) == 0)
        updateBattery();

    // Lista de jogos mudou: recarrega so com a home na frente e sem nada por cima.
    if (gamesDirty && sysapp::inForeground())
    {
        auto stack = brls::Application::getActivitiesStack();
        if (!stack.empty() && stack.back() == this)
        {
            gamesDirty = false;
            reloadGames();
        }
    }
}

void HomeActivity::updateBattery()
{
    if (!batteryLabel)
        return;

#ifdef __SWITCH__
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
    std::snprintf(text, sizeof text, "Bateria %u%%%s", (unsigned)percentage, charging ? " +" : "");
    batteryLabel->setText(text);
    updateNetwork();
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

void HomeActivity::fillNetStats()
{
    if (!netStatValue[0] || !netStatValue[1] || !netStatValue[2])
        return;
    std::string type, ssid, ip;
    int strength = 0;
    if (readNetwork(type, ssid, strength, ip))
    {
        char signal[16];
        std::snprintf(signal, sizeof signal, "%d de 3", strength);
        netStatValue[0]->setText(type == "Cabo" ? std::string("Cabo") : (ssid.empty() ? type : ssid));
        netStatValue[1]->setText(type == "Cabo" ? std::string("-") : std::string(signal));
        netStatValue[2]->setText(ip.empty() ? std::string("-") : ip);
    }
    else
    {
        netStatValue[0]->setText(type.empty() ? "Sem conexao" : type + " desconectado");
        netStatValue[1]->setText("-");
        netStatValue[2]->setText("-");
    }
}

void HomeActivity::updateNetwork()
{
    fillNetStats();
    if (!networkLabel)
        return;
    std::string type, ssid, ip;
    int strength = 0;
    if (!readNetwork(type, ssid, strength, ip))
    {
        networkLabel->setText(type.empty() ? "Sem rede" : type + " desconectado");
        return;
    }
    // Barras de sinal desenhadas com caracteres simples (a fonte nao tem icones de Wi-Fi).
    std::string bars;
    for (int i = 0; i < 3; i++)
        bars += i < strength ? "|" : ".";
    networkLabel->setText(type == "Cabo" ? "Cabo conectado" : "Wi-Fi " + bars + (ssid.empty() ? "" : "  " + ssid));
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
        AccountProfile profile;
        if (R_SUCCEEDED(accountGetProfile(&profile, uid)))
        {
            AccountProfileBase base = {};
            AccountUserData data    = {};
            if (R_SUCCEEDED(accountProfileGet(&profile, &data, &base)) && base.nickname[0] != '\0')
                profileName = base.nickname;

            u32 size = 0;
            if (R_SUCCEEDED(accountProfileGetImageSize(&profile, &size)) && size > 0 && size < 512 * 1024)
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
    text->addView(makeLabel(title, DISPLAY_BOLD, 26, INK));
    auto* sub = makeLabel(subtitle, TEXT, 14, MUTED);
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
    stat->addView(makeLabel(label, TEXT_BOLD, 14, MUTED));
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

    // Grade 6x2 de atalhos. Navegacao vertical por coluna.
    const int COLUMNS = 6;
    std::vector<brls::Box*> tiles;
    // Abre o Album. Com override_key_0=R no Atmosphere, segurar R abre o hbmenu.
    tiles.push_back(makeTile("Album", "R: hbmenu", [this] { openAlbum(); }));
    tiles.push_back(makeTile("Controles", "parear e ordem", [this] { openControllers(); }));
    tiles.push_back(makeTile("Usuario", profileName.empty() ? "trocar perfil" : profileName,
        [this] { openUserSelector(); }));
    tiles.push_back(makeTile("Ajustes", "console e HOME", [this] { openSettings(); }));
    tiles.push_back(makeTile("Modulos", "segundo plano e RAM",
        [] { brls::Application::pushActivity(new BackgroundActivity()); }));
    tiles.push_back(makeTile("Desempenho", "clocks e temperatura", [this] { openPerformance(); }));
    tiles.push_back(makeTile("Navegador", "abrir um site", [this] { openBrowser(); }));
    tiles.push_back(makeTile("Mii", "criar e editar", [this] { openMii(); }));
    tiles.push_back(makeTile("Dormir", "modo de espera", [this] { doSleep(); }));
    tiles.push_back(makeTile("Reiniciar", "pede confirmacao", [this] { confirmPower(true); }));
    tiles.push_back(makeTile("Desligar", "pede confirmacao", [this] { confirmPower(false); }));
    tiles.push_back(makeTile("Atualizar", std::string("versao ") + updater::currentVersion(),
        [this] { checkUpdate(true); }, &updateValue));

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
            sdFree = formatSize((uint64_t)free) + " de " + formatSize((uint64_t)total);
        if (R_SUCCEEDED(nsGetFreeSpaceSize(NcmStorageId_BuiltInUser, &free))
            && R_SUCCEEDED(nsGetTotalSpaceSize(NcmStorageId_BuiltInUser, &total)) && total > 0)
            nandFree = formatSize((uint64_t)free) + " de " + formatSize((uint64_t)total);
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
    char counts[48];
    std::snprintf(counts, sizeof counts, "%u jogos, %u homebrews", (unsigned)games.size(), (unsigned)homebrews.size());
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
    profileName.clear();
    avatar.clear();
    loadProfile();
    if (profileLabel)
        profileLabel->setText(profileName.empty() ? "Usuario" : profileName);
    if (avatarImage && !avatar.empty())
    {
        avatarImage->setImageFromMem(avatar.data(), (int)avatar.size());
        avatarImage->setVisibility(brls::Visibility::VISIBLE);
        if (avatarMono)
            avatarMono->setVisibility(brls::Visibility::GONE);
    }
}

void HomeActivity::toggleTheme(bool quiet)
{
    bool wanted = !darkTheme;
    writeDarkTheme(wanted);
    applyThemeNow(wanted);
    if (quiet)
        return; // Ajustes mostra o proprio aviso
    if (darkTheme != wanted)
        showToast("O pacote de tema ativo define claro ou escuro.");
    else
        showToast(darkTheme ? "Tema escuro aplicado." : "Tema claro aplicado.");
}

// Aplica a paleta nova na hora: recolore as telas abertas da paleta antiga para a nova.
// Views desenhadas a mao ja leem INK/CREAM a cada quadro. Fundo, icones e musica do pacote
// so trocam ao reabrir o HOME.
void HomeActivity::applyThemeNow(bool dark)
{
    auto from = ui::palette();
    darkTheme = theme::apply(dark);
    auto to   = ui::palette();
    for (auto* activity : brls::Application::getActivitiesStack())
        if (activity && activity->getContentView())
            ui::recolorTree(activity->getContentView(), from, to);
    if (themeValue)
        themeValue->setText(darkTheme ? "escuro" : "claro");
    sysapp::log("tema: aplicado ao vivo (%s)", darkTheme ? "escuro" : "claro");
}

void HomeActivity::closeRunningApp()
{
    if (!sysapp::appRunning())
    {
        showToast("Nenhum jogo em segundo plano");
        return;
    }
    // Fechar pode levar alguns segundos (o jogo salva ao receber o pedido de saida):
    // mostra o aviso neste quadro e fecha no proximo.
    showToast("Fechando " + runningTitle() + "...");
    brls::sync(
        [this]
        {
            if (!sysapp::appRunning())
                return;
            sysapp::closeApplication();
            onAppGone();
            showToast("Software fechado");
        });
}

void HomeActivity::onAppGone()
{
    refreshYHint();
    if (heroEyebrow && currentTab == Tab::Games)
        heroEyebrow->setText("JOGO SELECIONADO");
    // O homebrew fechou: devolve o USB para a tela no PC.
    if (config::getBool("usb_view", false))
        usbview::start();
}

void HomeActivity::askCloseRunning()
{
    if (!sysapp::appRunning())
        return;
    std::string title = runningTitle();
    confirmAction("Fechar " + title + "?", "O progresso que nao foi salvo sera perdido.", "Fechar", true,
        [this] { closeRunningApp(); });
}

void HomeActivity::refreshYHint()
{
    if (yHintLabel)
        yHintLabel->setText(sysapp::appRunning() && currentTab != Tab::System ? "Fechar jogo" : "Sistema");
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
        std::snprintf(msg, sizeof msg, "Nao foi possivel dormir (0x%x)", (unsigned)rc);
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
    bool closeParent, std::function<void()> onConfirm)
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
    panel->addView(makeLabel(title, DISPLAY_BOLD, 44, INK));
    auto* noteLabel = makeLabel(note, TEXT, 20, MUTED);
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
        auto* label = makeLabel(text, TEXT_BOLD, 22, fg);
        label->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        button->addView(label);
        return button;
    };

    auto* cancel  = makeButton("Cancelar", CREAM, INK);
    auto* confirm = makeButton(confirmText, nvgRGB(0xd9, 0x3a, 0x2b), nvgRGB(255, 255, 255));
    confirm->setMarginLeft(16);
    buttons->addView(cancel);
    buttons->addView(confirm);
    panel->addView(buttons);
    backdrop->addView(panel);

    auto close = [](brls::View*)
    {
        brls::Application::popActivity();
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

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(520);
    panel->setPadding(30, 32, 26, 32);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    panel->addView(makeLabel("Opcoes de energia", DISPLAY_BOLD, 40, INK));

    auto makeButton = [](const std::string& text, const std::string& hint, NVGcolor bg, NVGcolor fg, NVGcolor hintColor)
    {
        auto* button = new brls::Box(brls::Axis::COLUMN);
        button->setHeight(76);
        button->setMarginTop(14);
        button->setPadding(0, 24, 0, 24);
        button->setCornerRadius(12);
        button->setBackgroundColor(bg);
        button->setJustifyContent(brls::JustifyContent::CENTER);
        button->setFocusable(true);
        button->setHighlightCornerRadius(14);
        button->setHideHighlightBackground(true);
        button->addView(makeLabel(text, TEXT_BOLD, 24, fg));
        button->addView(makeLabel(hint, TEXT, 16, hintColor));
        return button;
    };

    auto* sleep    = makeButton("Descansar", "Modo de descanso", CREAM, INK, MUTED);
    auto* shutdown = makeButton("Desligar", "Jogos abertos sao fechados sem salvar", nvgRGB(0xd9, 0x3a, 0x2b),
        nvgRGB(255, 255, 255), nvgRGBA(255, 255, 255, 200));
    auto* reboot = makeButton("Reiniciar", "Jogos abertos sao fechados sem salvar", CREAM, INK, MUTED);
    sleep->setMarginTop(22);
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

void HomeActivity::openOptions(size_t index, Tab tab)
{
    const auto& list = tab == Tab::Games ? games : homebrews;
    if (index >= list.size())
        return;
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
        sub = "Versao " + game.version;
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
            bool wide = field.first == "ARQUIVO";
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
            cell->addView(makeLabel(field.first, TEXT_BOLD, 14, MUTED));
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
            row->addView(makeLabel(title, TEXT_BOLD, 23, danger ? nvgRGB(0xd9, 0x3a, 0x2b) : INK));
            auto* text = makeLabel(desc, TEXT, 17, MUTED);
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
                        confirmAction("Fechar " + title + "?", "O progresso que nao foi salvo sera perdido.", "Fechar",
                            true, [this] { closeRunningApp(); });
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
                    confirmAction("Arquivar " + title + "?",
                        "O software sera apagado para liberar espaco. Os dados salvos continuam no console.", "Arquivar",
                        true, [this, id, title] { removeGame(id, title, false); });
                });
            addAction("Apagar o software",
                "Remove o software e o icone do menu. Os dados salvos nao sao apagados.", true,
                [this, id, title]
                {
                    confirmAction("Apagar " + title + "?",
                        "O software e o icone serao removidos. Os dados salvos continuam no console.", "Apagar", true,
                        [this, id, title] { removeGame(id, title, true); });
                });
        }
        else
        {
            std::string path  = game.nroPath;
            std::string title = game.title;
            addAction("Apagar o homebrew", "Apaga o arquivo .nro do cartao SD. Outros arquivos da pasta continuam.", true,
                [this, path, title]
                {
                    confirmAction("Apagar " + title + "?", "O arquivo .nro sera apagado do cartao SD.", "Apagar", true,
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
        item->addView(makeLabel(text, TEXT_BOLD, 22, INK));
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
            row->addView(makeLabel(title, TEXT_BOLD, 23, INK));
            auto* text = makeLabel(desc, TEXT, 17, MUTED);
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
            addAction("Tirar da pasta " + folder, "Volta a aparecer sozinho na fileira.",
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
                        list.insert(list.begin(), std::move(item));
                        break;
                    }
                saveOrder(tab);
                rebuildRow(tab);
                focusItem(tab, 0);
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
        auto* pts = makeLabel(std::to_string(sum.points) + " de " + std::to_string(sum.totalPoints) + " pontos",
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
            open->addView(makeLabel("Abrir o Greeny", TEXT_BOLD, 21, INK));
            auto* note = makeLabel("perfil, rankings e amigos", TEXT, 17, MUTED);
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
                status = item.unlockedAt ? formatDate(item.unlockedAt) : "Desbloqueada";
            else if (item.hasProgress)
                status = "Progresso " + std::to_string(item.progress);
            auto* right = new brls::Box(brls::Axis::COLUMN);
            right->setShrink(0);
            right->setAlignItems(brls::AlignItems::FLEX_END);
            auto* points = makeLabel(std::to_string(item.points) + " pts", TEXT_BOLD, 18, item.unlocked ? INK : MUTED);
            points->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
            right->addView(points);
            if (!status.empty())
            {
                auto* when = makeLabel(status, TEXT, 15, MUTED);
                when->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
                when->setMarginTop(3);
                right->addView(when);
            }
            row->addView(right);
        }

        scroll->setContentView(listBox);
        detail->addView(scroll);

        auto* credit = makeLabel(std::string(greeny::CREDIT) + "  \xC2\xB7  " + greeny::CREDIT_URL, TEXT_BOLD, 15, MUTED);
        credit->setMarginTop(8);
        detail->addView(credit);
    };

    auto* first = addMenuItem("Informacoes do software", showInfo);
    if (isGame && greeny::summary(game.programId).any())
        addMenuItem("Conquistas", showAchievements);
    addMenuItem(isGame ? "Gerenciar software" : "Gerenciar homebrew", showManage);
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
    auto order = config::getList("order_" + tabCode(tab));
    if (order.empty())
        return;
    auto& list = listFor(tab);
    // Itens da ordem salva primeiro (na ordem salva); novos itens depois, em ordem alfabetica.
    std::stable_sort(list.begin(), list.end(),
        [&order](const HomeGame& a, const HomeGame& b)
        {
            auto pa = std::find(order.begin(), order.end(), keyFor(a));
            auto pb = std::find(order.begin(), order.end(), keyFor(b));
            return pa < pb;
        });
}

void HomeActivity::saveOrder(Tab tab)
{
    std::vector<std::string> keys;
    for (const auto& item : listFor(tab))
        keys.push_back(keyFor(item));
    config::setList("order_" + tabCode(tab), keys);
}

std::vector<std::string> HomeActivity::folderNames(Tab tab)
{
    return config::getList("folders_" + tabCode(tab));
}

std::string HomeActivity::folderOf(Tab tab, const std::string& key)
{
    for (const auto& name : folderNames(tab))
    {
        auto members = config::getList("folder_" + tabCode(tab) + "_" + name);
        if (std::find(members.begin(), members.end(), key) != members.end())
            return name;
    }
    return "";
}

void HomeActivity::setFolder(Tab tab, const std::string& key, const std::string& folder)
{
    auto names = folderNames(tab);
    for (const auto& name : names)
    {
        std::string id = "folder_" + tabCode(tab) + "_" + name;
        auto members   = config::getList(id);
        members.erase(std::remove(members.begin(), members.end(), key), members.end());
        if (name == folder)
            members.push_back(key);
        config::setList(id, members);
    }
    if (!folder.empty() && std::find(names.begin(), names.end(), folder) == names.end())
    {
        names.push_back(folder);
        config::setList("folders_" + tabCode(tab), names);
        config::setList("folder_" + tabCode(tab) + "_" + folder, { key });
    }
    // Pastas vazias somem.
    std::vector<std::string> kept;
    for (const auto& name : names)
        if (!config::getList("folder_" + tabCode(tab) + "_" + name).empty())
            kept.push_back(name);
        else
            config::set("folder_" + tabCode(tab) + "_" + name, "");
    config::setList("folders_" + tabCode(tab), kept);
}

std::vector<size_t> HomeActivity::folderMembers(Tab tab, const std::string& folder)
{
    std::vector<size_t> out;
    const auto& list = listFor(tab);
    for (size_t i = 0; i < list.size(); i++)
        if (folderOf(tab, keyFor(list[i])) == folder)
            out.push_back(i);
    return out;
}

namespace
{
// Miniaturas 2x2 dos primeiros itens da pasta.
class FolderPreview : public brls::View
{
  public:
    explicit FolderPreview(std::vector<std::pair<int, NVGcolor>> items)
        : items(std::move(items))
    {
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
            if (items[i].first)
                nvgFillPaint(vg, nvgImagePattern(vg, cx, cy, cell, cell, 0, items[i].first, getAlpha()));
            else
                nvgFillColor(vg, a(items[i].second));
            nvgFill(vg);
        }
    }

  private:
    std::vector<std::pair<int, NVGcolor>> items;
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
    cover->setHighlightPadding(4);
    cover->setHighlightCornerRadius(13);
    cover->setHideHighlightBackground(true);
    std::vector<std::pair<int, NVGcolor>> items;
    for (size_t i = 0; i < members.size() && i < 4; i++)
        items.push_back({ textureFor(list[members[i]]), list[members[i]].color });
    auto* preview = new FolderPreview(items);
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
            char text[48];
            std::snprintf(text, sizeof text, "Pasta com %u itens", (unsigned)members.size());
            fake.studio = text;
            updateHero(fake);
            if (heroEyebrow)
                heroEyebrow->setText("PASTA");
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
    options.push_back("Nova pasta...");
    std::string current = folderOf(tab, key);
    int selected        = -1;
    for (size_t i = 0; i < names.size(); i++)
        if (names[i] == current)
            selected = (int)i;
    auto token = alive;
    chooseOption("Escolha a pasta", options, selected,
        [this, token, key, tab, names](int pick)
        {
            if (!*token)
                return;
            std::string folder;
            if (pick < (int)names.size())
                folder = names[(size_t)pick];
            else
            {
                if (!askText("Nome da pasta", "", 24, folder))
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
            showToast("Movido para a pasta " + folder);
        });
}

void HomeActivity::moveItem(size_t index, Tab tab, int delta)
{
    auto& list = listFor(tab);
    if (index >= list.size())
        return;
    // Vizinho visivel (itens dentro de pastas nao aparecem na fileira).
    long other = (long)index;
    do
        other += delta;
    while (other >= 0 && other < (long)list.size() && !folderOf(tab, keyFor(list[(size_t)other])).empty());
    if (other < 0 || other >= (long)list.size())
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
        std::string folder = folderOf(tab, keyFor(list[i]));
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
    std::string nro = sysapp::runningHomebrew();
    uint64_t id     = sysapp::runningProgramId();
    Tab tab         = nro.empty() ? Tab::Games : Tab::Homebrews;
    auto& list      = listFor(tab);
    auto it         = std::find_if(list.begin(), list.end(), [&](const HomeGame& g)
        { return nro.empty() ? (id && g.programId == id) : g.nroPath == nro; });
    if (it == list.end())
        return;
    if (it != list.begin())
    {
        std::rotate(list.begin(), it, it + 1);
        saveOrder(tab);
        rebuildRow(tab);
    }
    if (tab != currentTab)
        return;
    updateHero(list.front());
    focusRow(tab);
}

void HomeActivity::reloadGames()
{
    bool focused = currentTab == Tab::Games;
    if (focused)
        dropFocus();
    Row& row = rowFor(Tab::Games);
    if (row.box)
        row.box->clearViews(true);
    if (heroIcon && focused)
        static_cast<TextureView*>(heroIcon)->setTexture(0);
    loadGames();
    rebuildRow(Tab::Games);
    if (!focused)
        return;
    if (!games.empty())
        updateHero(games.front());
    focusRow(Tab::Games);
}

std::string HomeActivity::statusText()
{
    std::string out;
    std::string type, ssid, ip;
    int strength = 0;
    if (readNetwork(type, ssid, strength, ip))
        out = type == "Cabo" ? "Cabo" : "Wi-Fi " + std::string((size_t)std::max(0, std::min(strength, 3)), '|');
    else
        out = "Sem rede";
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
        std::string nro = sysapp::runningHomebrew();
        uint64_t id     = sysapp::runningProgramId();
        auto& list      = nro.empty() ? games : homebrews;
        for (auto& entry : list)
            if (nro.empty() ? entry.programId == id : entry.nroPath == nro)
            {
                info.pausedTitle    = entry.title;
                info.pausedTexture  = textureFor(entry);
                info.pausedColor    = entry.color;
                info.pausedMonogram = entry.monogram;
                break;
            }
        if (info.pausedTitle.empty())
        {
            info.pausedTitle    = nro.empty() ? "Jogo aberto" : "Homebrew aberto";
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
    SettingsContext context;
    for (const auto& game : games)
        if (game.programId)
            context.hosts.emplace_back(game.title, game.programId);
    context.isDark      = [this] { return darkTheme; };
    auto token          = alive;
    context.toggleTheme = [this, token]
    {
        if (*token)
            toggleTheme(true);
    };
    context.themeChanged = [this, token]
    {
        if (*token)
            applyThemeNow(readDarkTheme());
    };
    context.changed     = [this, token]
    {
        if (*token)
            applyAudio(true);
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
    if (!askText("Endereco do site", url, 500, url) || url.empty() || url == "https://")
        return;
    if (url.find("://") == std::string::npos)
        url = "https://" + url;
    config::set("last_url", url);
    Result rc = sysapp::openWebPage(url);
    if (R_FAILED(rc))
    {
        char text[64];
        std::snprintf(text, sizeof text, "Navegador indisponivel (0x%x)", (unsigned)rc);
        showToast(text);
    }
}

void HomeActivity::openMii()
{
    Result rc = sysapp::openMiiEdit();
    if (R_FAILED(rc))
    {
        char text[64];
        std::snprintf(text, sizeof text, "Editor de Mii indisponivel (0x%x)", (unsigned)rc);
        showToast(text);
    }
}

void HomeActivity::reloadRow()
{
    if (currentTab == Tab::System)
        return;
    // Pasta, Opcoes ou dialogo por cima guardam indices e texturas da lista
    // antiga: fecha tudo antes de recarregar.
    closeOverlays(
        [this]
        {
            if (currentTab == Tab::System)
                return;
            dropFocus();
            // Primeiro destroi as capas (que usam as texturas), depois recarrega a lista.
            Row& row = rowFor(currentTab);
            if (row.box)
                row.box->clearViews(true);
            if (heroIcon)
                static_cast<TextureView*>(heroIcon)->setTexture(0);
            if (currentTab == Tab::Games)
                loadGames();
            else
                loadHomebrews();
            rebuildRow(currentTab);
            focusRow(currentTab);
        });
}

void HomeActivity::removeGame(uint64_t programId, const std::string& title, bool completely)
{
    if (programId == sysapp::runningProgramId())
    {
        sysapp::closeApplication();
        onAppGone();
    }
    Result rc = completely ? nsDeleteApplicationCompletely(programId) : nsDeleteApplicationEntity(programId);
    if (R_FAILED(rc))
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "Falha ao %s %s (0x%x)", completely ? "apagar" : "arquivar", title.c_str(),
            (unsigned)rc);
        showToast(msg);
        return;
    }
    reloadRow();
    showToast(title + (completely ? " apagado" : " arquivado"));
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
        showToast("Falha ao apagar " + title);
        return;
    }
    reloadRow();
    showToast(title + " apagado");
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
        std::snprintf(msg, sizeof msg, "Falha ao verificar (0x%x)", (unsigned)rc);
        showToast(msg);
        return;
    }
    verifyRunning = true;
    verifyTitle   = title;
    showToast("Verificando " + title + "...");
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
            std::snprintf(msg, sizeof msg, "Verificando %s: %d%%", verifyTitle.c_str(),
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
        showToast("Nenhum dado corrompido em " + verifyTitle);
    else
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "Dados corrompidos em %s (0x%x)", verifyTitle.c_str(),
            (unsigned)(R_FAILED(rc) ? rc : detail));
        showToast(msg);
    }
}
