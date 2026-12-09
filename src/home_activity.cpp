// Home do Switch Home: lista real de jogos (ns), homebrews (.nro) e abas.

#include "home_activity.hpp"

#include <algorithm>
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
#include <switch/applets/album_la.h>
#include <switch/applets/hid_la.h>
#include <switch/applets/psel.h>

namespace
{

// Paleta do tema atual. Trocada por applyTheme() antes da tela ser montada.
NVGcolor CREAM;
NVGcolor INK;
NVGcolor MUTED;
NVGcolor BAND;
NVGcolor SURFACE;

void applyTheme(bool dark)
{
    if (dark)
    {
        CREAM   = nvgRGB(0x0a, 0x09, 0x10);
        INK     = nvgRGB(0xf4, 0xf0, 0xe6);
        MUTED   = nvgRGB(0x8a, 0x85, 0x90);
        BAND    = nvgRGB(0x1b, 0x19, 0x24);
        SURFACE = nvgRGB(0x24, 0x21, 0x2e);
    }
    else
    {
        CREAM   = nvgRGB(0xf4, 0xf0, 0xe6);
        INK     = nvgRGB(0x1d, 0x1a, 0x14);
        MUTED   = nvgRGB(0x8a, 0x85, 0x77);
        BAND    = nvgRGB(0xd9, 0xd1, 0xbd);
        SURFACE = nvgRGB(0xe6, 0xdf, 0xcc);
    }
}

const char* THEME_FILE = "sdmc:/switch/switch-home/theme.txt";

bool readDarkTheme()
{
    FILE* file = std::fopen(THEME_FILE, "r");
    if (!file)
        return false;
    char buffer[16] = {};
    size_t read     = std::fread(buffer, 1, sizeof buffer - 1, file);
    std::fclose(file);
    std::string value(buffer, read);
    return value.find("dark") != std::string::npos;
}

void writeDarkTheme(bool dark)
{
    ::mkdir("sdmc:/switch/switch-home", 0777);
    FILE* file = std::fopen(THEME_FILE, "w");
    if (!file)
        return;
    std::fputs(dark ? "dark\n" : "light\n", file);
    std::fclose(file);
}

const std::string DISPLAY      = "switch-home/display";
const std::string DISPLAY_BOLD = "switch-home/display-bold";
const std::string TEXT         = "switch-home/text";
const std::string TEXT_BOLD    = "switch-home/text-bold";

// Label com fonte propria. Fontes sao carregadas no main.cpp antes da atividade.
class UiLabel : public brls::Label
{
  public:
    explicit UiLabel(const std::string& fontName)
    {
        int handle = brls::Application::getFont(fontName);
        if (handle != brls::FONT_INVALID)
            this->font = handle;
    }
};

brls::Label* makeLabel(const std::string& text, const std::string& font, float size, NVGcolor color)
{
    auto* label = new UiLabel(font);
    label->setText(text);
    label->setFontSize(size);
    label->setTextColor(color);
    label->setSingleLine(true);
    label->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    return label;
}

std::string upper(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char)std::toupper(c); });
    return value;
}

std::string initials(const std::string& value)
{
    std::string out;
    bool start = true;
    for (char c : value)
    {
        unsigned char u = (unsigned char)c;
        if (std::isalnum(u))
        {
            if (start)
            {
                out += (char)std::toupper(u);
                start = false;
                if (out.size() >= 2)
                    break;
            }
        }
        else
            start = true;
    }
    return out.empty() ? "?" : out;
}

NVGcolor colorFor(uint64_t id)
{
    static const NVGcolor palette[] = {
        nvgRGB(0xb3, 0x31, 0x1a), nvgRGB(0x1b, 0x24, 0x36), nvgRGB(0xc9, 0x4b, 0x8e),
        nvgRGB(0x4f, 0x7a, 0x2a), nvgRGB(0xd9, 0x2b, 0x1e), nvgRGB(0x2f, 0x8f, 0x86),
        nvgRGB(0x8a, 0x2b, 0xd9), nvgRGB(0x3b, 0x8f, 0xbf), nvgRGB(0xb9, 0x8a, 0x2e),
        nvgRGB(0x6a, 0x3d, 0x9a),
    };
    const size_t count = sizeof(palette) / sizeof(palette[0]);
    return palette[(size_t)((id ^ (id >> 17)) % count)];
}

std::string formatSize(uint64_t bytes)
{
    char text[32];
    double value = (double)bytes;
    if (value >= 1024.0 * 1024 * 1024)
        std::snprintf(text, sizeof text, "%.1f GB", value / (1024.0 * 1024 * 1024));
    else if (value >= 1024.0 * 1024)
        std::snprintf(text, sizeof text, "%.0f MB", value / (1024.0 * 1024));
    else
        std::snprintf(text, sizeof text, "%.0f KB", value / 1024.0);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::string formatPlaytime(uint64_t minutes)
{
    char text[32];
    if (minutes < 60)
        std::snprintf(text, sizeof text, "%u min", (unsigned)minutes);
    else
        std::snprintf(text, sizeof text, "%uh %02um", (unsigned)(minutes / 60), (unsigned)(minutes % 60));
    return text;
}

std::string formatDate(uint64_t posix)
{
    std::time_t when = (std::time_t)posix;
    std::tm local {};
    localtime_r(&when, &local);
    static const char* months[] = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
    char text[32];
    std::snprintf(text, sizeof text, "%d %s %d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900);
    return text;
}

// Icone desenhado sempre no tamanho atual da view (o brls::Image recorta ao redimensionar).
class IconView : public brls::View
{
  public:
    IconView(const std::vector<unsigned char>& data, float radius)
        : radius(radius)
    {
        texture = nvgCreateImageMem(brls::Application::getNVGContext(), 0,
            const_cast<unsigned char*>(data.data()), (int)data.size());
    }

    ~IconView() override
    {
        if (texture)
            nvgDeleteImage(brls::Application::getNVGContext(), texture);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (!texture)
            return;
        NVGpaint paint = nvgImagePattern(vg, x, y, width, height, 0, texture, getAlpha());
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, radius);
        nvgFillPaint(vg, paint);
        nvgFill(vg);
    }

  private:
    int texture = 0;
    float radius;
};

// Icone de botao do controle desenhado a mao: circulo (A, B, X, Y) ou pilula (L, R),
// preenchido com a cor do texto e a letra vazada, como no rodape da HOME do sistema.
class ButtonIcon : public brls::View
{
  public:
    explicit ButtonIcon(const std::string& key)
        : key(key)
    {
        float h = 30;
        float w = key.size() > 1 || key == "L" || key == "R" ? 40 : 30;
        setDimensions(w, h);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        if (width > height)
            nvgRoundedRect(vg, x, y, width, height, height / 2);
        else
            nvgCircle(vg, x + width / 2, y + height / 2, height / 2);
        nvgFillColor(vg, a(INK));
        nvgFill(vg);

        int face = brls::Application::getFont(TEXT_BOLD);
        if (face == brls::FONT_INVALID)
            face = brls::Application::getFont(brls::FONT_REGULAR);
        nvgFontFaceId(vg, face);
        nvgFontSize(vg, height * 0.6f);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(CREAM));
        nvgText(vg, x + width / 2, y + height / 2 + 1, key.c_str(), nullptr);
    }

  private:
    std::string key;
};

// Painel sobre a home: a tela de baixo continua desenhada (escurecida pelo fundo).
class OverlayActivity : public brls::Activity
{
  public:
    explicit OverlayActivity(brls::View* view)
        : brls::Activity(view)
    {
    }
    bool isTranslucent() override { return true; }
};

const float COVER_SMALL = 168.0f;
const float COVER_BIG   = 204.0f;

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

  private:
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
    darkTheme = readDarkTheme();
    applyTheme(darkTheme);

#ifdef __SWITCH__
    if (R_SUCCEEDED(psmInitialize()))
        psmReady = true;
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User)))
        nifmReady = true;
#endif
}

HomeActivity::~HomeActivity()
{
    *alive = false;
#ifdef __SWITCH__
    if (psmReady)
        psmExit();
    if (nifmReady)
        nifmExit();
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
    heroImage = new brls::Image();
    heroImage->setDimensions(200, 200);
    heroImage->setScalingType(brls::ImageScalingType::FILL);
    heroImage->setVisibility(brls::Visibility::GONE);
    heroCover->addView(heroImage);
    middle->addView(heroCover);

    root->addView(middle);

    // ------------------------------------------------------------------ fileira
    auto* scroll = new brls::HScrollingFrame();
    scroll->setHeight(282);
    scroll->setShrink(0);
    // NATURAL (padrao) so rola a lista quando o proximo jogo nao cabe inteiro
    // na tela, sem trocar o selecionado; CENTERED faz o foco sempre andar.
    scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    // HScrollingFrame nao aceita padding (chama fatal() no borealis e trava a tela);
    // o espacamento lateral vai no conteudo.
    rowBox = new brls::Box(brls::Axis::ROW);
    rowBox->setHeight(282);
    rowBox->setPadding(0, 64, 0, 64);
    rowBox->setAlignItems(brls::AlignItems::FLEX_END);
    rowBox->setPaddingBottom(10);
    scroll->setContentView(rowBox);
    root->addView(scroll);
    rowScroll = scroll;
    // Foco inicial na fileira (primeiro jogo), nao nas abas.
    root->setDefaultFocusedIndex(root->getChildren().size() - 1);

    // ---------------------------------------------------------------- aba sistema
    buildSystemTab();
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
    hintsLeft->addView(makeHint("L R", "Trocar aba"));
    hintsLeft->addView(makeHint("Y", "Sistema"));

    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);
    hintsRight->addView(makeLabel(std::string("Switch Home ") + updater::currentVersion(), TEXT_BOLD, 14, MUTED));

    hints->addView(hintsLeft);
    hints->addView(hintsRight);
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

    rebuildRow();
    updateClock();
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

brls::Box* HomeActivity::makeCard(const HomeGame& game, size_t index, Tab tab)
{
    auto* card = new brls::Box(brls::Axis::COLUMN);
    card->setMarginRight(18);
    card->setAlignItems(brls::AlignItems::CENTER);

    auto* name = makeLabel(game.title, TEXT_BOLD, 19, INK);
    name->setMarginTop(14);

    // So a capa e focavel: o seletor azul fica em volta da imagem e o nome fica fora.
    auto* cover = new CoverBox(card, name);
    cover->setCornerRadius(10);
    cover->setBackgroundColor(game.color);
    cover->setClipsToBounds(true);
    cover->setAlignItems(brls::AlignItems::CENTER);
    cover->setJustifyContent(brls::JustifyContent::CENTER);
    cover->setFocusable(true);
    cover->setHighlightPadding(4);
    cover->setHighlightCornerRadius(13);
    cover->setHideHighlightBackground(true);

    if (game.icon.empty())
    {
        auto* mono = makeLabel(game.monogram, DISPLAY, 44, nvgRGBA(255, 255, 255, 210));
        mono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        cover->addView(mono);
    }
    else
    {
        auto* img = new IconView(game.icon, 10);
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
    // "L R" vira dois icones lado a lado.
    size_t start = 0;
    while (start < key.size())
    {
        size_t end = key.find(' ', start);
        if (end == std::string::npos)
            end = key.size();
        auto* icon = new ButtonIcon(key.substr(start, end - start));
        if (start > 0)
            icon->setMarginLeft(6);
        hint->addView(icon);
        start = end + 1;
    }
    auto* label = makeLabel(text, TEXT, 20, INK);
    label->setMarginLeft(9);
    hint->addView(label);
    return hint;
}

void HomeActivity::rebuildRow()
{
    if (!rowBox)
        return;

    rowBox->clearViews(true);

    const auto& list = currentTab == Tab::Games ? games : homebrews;
    for (size_t i = 0; i < list.size(); i++)
        rowBox->addView(makeCard(list[i], i, currentTab));

    if (list.empty())
    {
        rowBox->addView(makeLabel(currentTab == Tab::Games ? "Nenhum jogo instalado." : "Nenhum .nro em sdmc:/switch.",
            TEXT, 20, MUTED));
    }

    rowBox->setDefaultFocusedIndex(0);
    if (!list.empty())
        updateHero(list.front());
    else
    {
        HomeGame empty;
        empty.title    = "Vazio";
        empty.monogram = "?";
        empty.color    = MUTED;
        updateHero(empty);
    }
}

void HomeActivity::switchTab(Tab tab)
{
    if (tab == currentTab)
        return;

    brls::Application::giveFocus(nullptr);
    currentTab = tab;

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
    if (heroSection)
        heroSection->setVisibility(system ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (rowScroll)
        rowScroll->setVisibility(system ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (systemBox)
        systemBox->setVisibility(system ? brls::Visibility::VISIBLE : brls::Visibility::GONE);

    if (system)
    {
        if (systemFirstRow)
            brls::Application::giveFocus(systemFirstRow);
        return;
    }

    rebuildRow();
    brls::View* first = rowBox ? rowBox->getDefaultFocus() : nullptr;
    if (first)
        brls::Application::giveFocus(first);
}

void HomeActivity::updateHero(const HomeGame& game)
{
    if (heroEyebrow)
        heroEyebrow->setText(currentTab == Tab::Games ? "JOGO SELECIONADO" : "HOMEBREW SELECIONADO");
    if (heroCover)
        heroCover->setBackgroundColor(game.color);
    if (heroMono)
        heroMono->setText(game.monogram);
    if (heroTitle)
        heroTitle->setText(upper(game.title));
    if (heroStudio)
        heroStudio->setText(game.studio);
    if (heroInfo)
    {
        heroInfo->clearViews(true);
        if (!game.version.empty())
            heroInfo->addView(makeInfoChip("VERSAO", game.version));
        if (game.sizeBytes > 0)
            heroInfo->addView(makeInfoChip("TAMANHO", formatSize(game.sizeBytes)));
        if (game.playMinutes > 0)
            heroInfo->addView(makeInfoChip("TEMPO DE JOGO", formatPlaytime(game.playMinutes)));
        if (game.lastPlayed > 0)
            heroInfo->addView(makeInfoChip("ULTIMA VEZ", formatDate(game.lastPlayed)));
        if (!game.nroPath.empty())
        {
            std::string path = game.nroPath;
            if (path.rfind("sdmc:", 0) == 0)
                path = path.substr(5);
            if (heroInfo->getChildren().size() < 3)
                heroInfo->addView(makeInfoChip("ARQUIVO", path));
        }
    }
    if (heroImage)
    {
        if (!game.icon.empty())
        {
            heroImage->setImageFromMem(game.icon.data(), (int)game.icon.size());
            heroImage->setVisibility(brls::Visibility::VISIBLE);
        }
        else
            heroImage->setVisibility(brls::Visibility::GONE);
    }
}

void HomeActivity::launch(const HomeGame& game)
{
    if (!game.nroPath.empty())
    {
        if (!envHasNextLoad())
        {
            showToast("Abrir NRO so funciona a partir do hbmenu");
            return;
        }
        if (R_FAILED(envSetNextLoad(game.nroPath.c_str(), game.nroPath.c_str())))
        {
            showToast("Falha ao preparar " + game.title);
            return;
        }
        brls::Application::quit();
        return;
    }

    if (game.programId == 0)
        return;

    AppletApplication app;
    Result rc = appletCreateApplication(&app, game.programId);
    if (R_SUCCEEDED(rc))
    {
        rc = appletApplicationStart(&app);
        appletApplicationClose(&app);
    }
    if (R_FAILED(rc))
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "Falha ao abrir %s (0x%08x)", game.title.c_str(), rc);
        showToast(msg);
    }
}

void HomeActivity::loadGames()
{
    games.clear();
    if (R_FAILED(nsInitialize()))
        return;

    bool pdmReady = R_SUCCEEDED(pdmqryInitialize());

    static NsApplicationRecord records[128];
    s32 count = 0;
    if (R_SUCCEEDED(nsListApplicationRecord(records, 128, 0, &count)))
    {
        auto* control = (NsApplicationControlData*)std::malloc(sizeof(NsApplicationControlData));
        if (control)
        {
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

                // Tamanho ocupado: 4 entradas {storage, pad[7], app, patch, aoc}.
                NsApplicationOccupiedSize occupied = {};
                if (R_SUCCEEDED(nsCalculateApplicationOccupiedSize(id, &occupied)))
                {
                    for (int e = 0; e < 4; e++)
                    {
                        const u64* sizes = (const u64*)(occupied.unk_x0 + e * 0x20 + 8);
                        game.sizeBytes += sizes[0] + sizes[1] + sizes[2];
                    }
                }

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
            std::free(control);
        }
    }
    if (pdmReady)
        pdmqryExit();
    nsExit();

    std::sort(games.begin(), games.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });
}

void HomeActivity::loadHomebrews()
{
    homebrews.clear();
    scanHomebrewDir("sdmc:/switch", 2);
    std::sort(homebrews.begin(), homebrews.end(), [](const HomeGame& a, const HomeGame& b) { return a.title < b.title; });
}

void HomeActivity::scanHomebrewDir(const std::string& dir, int depth)
{
    DIR* handle = opendir(dir.c_str());
    if (!handle)
        return;

    struct dirent* entry;
    while ((entry = readdir(handle)))
    {
        std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;

        std::string full = dir + "/" + name;
        struct stat info;
        if (stat(full.c_str(), &info) != 0)
            continue;

        if (S_ISDIR(info.st_mode))
        {
            if (depth > 0)
                scanHomebrewDir(full, depth - 1);
            continue;
        }

        if (name.size() < 5)
            continue;
        std::string ext = name.substr(name.size() - 4);
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (ext != ".nro")
            continue;

        HomeGame game;
        game.title    = name.substr(0, name.size() - 4);
        game.studio   = "Homebrew";
        game.nroPath  = full;
        game.monogram = initials(game.title);
        game.color    = colorFor(std::hash<std::string> {}(full));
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

void HomeActivity::updateNetwork()
{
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
    // Registro simples para descobrir por que o perfil nao aparece em alguns modos de execucao.
    FILE* log = std::fopen("sdmc:/switch/switch-home/profile.log", "w");
    auto note = [log](const char* step, Result rc)
    {
        if (log)
            std::fprintf(log, "%s: 0x%x\n", step, (unsigned)rc);
    };

    Result rc = accountInitialize(AccountServiceType_System);
    note("accountInitialize(System)", rc);
    if (R_FAILED(rc))
    {
        rc = accountInitialize(AccountServiceType_Application);
        note("accountInitialize(Application)", rc);
    }
    if (R_FAILED(rc))
    {
        if (log)
            std::fclose(log);
        return;
    }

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
    {
        rc = accountGetLastOpenedUser(&uid);
        note("accountGetLastOpenedUser", rc);
        found = R_SUCCEEDED(rc) && accountUidIsValid(&uid);
    }
    if (!found)
    {
        rc = accountGetPreselectedUser(&uid);
        note("accountGetPreselectedUser", rc);
        found = R_SUCCEEDED(rc) && accountUidIsValid(&uid);
    }
    if (!found)
    {
        AccountUid uids[8] = {};
        s32 count          = 0;
        rc = accountListAllUsers(uids, 8, &count);
        note("accountListAllUsers", rc);
        if (R_SUCCEEDED(rc) && count > 0 && accountUidIsValid(&uids[0]))
        {
            uid   = uids[0];
            found = true;
        }
    }

    if (found)
    {
        AccountProfile profile;
        rc = accountGetProfile(&profile, uid);
        note("accountGetProfile", rc);
        if (R_SUCCEEDED(rc))
        {
            AccountProfileBase base = {};
            AccountUserData data    = {};
            rc = accountProfileGet(&profile, &data, &base);
            note("accountProfileGet", rc);
            if (R_SUCCEEDED(rc) && base.nickname[0] != '\0')
                profileName = base.nickname;

            u32 size = 0;
            rc = accountProfileGetImageSize(&profile, &size);
            note("accountProfileGetImageSize", rc);
            if (R_SUCCEEDED(rc) && size > 0 && size < 512 * 1024)
            {
                avatar.resize(size);
                u32 actual = 0;
                rc = accountProfileLoadImage(&profile, avatar.data(), size, &actual);
                note("accountProfileLoadImage", rc);
                if (R_SUCCEEDED(rc))
                    avatar.resize(actual);
                else
                    avatar.clear();
            }
            accountProfileClose(&profile);
        }
    }
    if (log)
    {
        std::fprintf(log, "found=%d name=%s avatar=%u\n", found ? 1 : 0, profileName.c_str(), (unsigned)avatar.size());
        std::fclose(log);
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
    tile->setPadding(20, 22, 18, 22);
    tile->setCornerRadius(14);
    tile->setBackgroundColor(SURFACE);
    tile->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    tile->setFocusable(true);
    tile->setHighlightPadding(4);
    tile->setHighlightCornerRadius(16);
    tile->setHideHighlightBackground(true);

    tile->addView(makeLabel(title, DISPLAY_BOLD, 30, INK));
    auto* sub = makeLabel(subtitle, TEXT, 17, MUTED);
    tile->addView(sub);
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

brls::Box* HomeActivity::makeInfoChip(const std::string& label, const std::string& value)
{
    auto* chip = new brls::Box(brls::Axis::COLUMN);
    chip->setMarginRight(30);
    chip->addView(makeLabel(label, TEXT_BOLD, 13, MUTED));
    auto* text = makeLabel(value, TEXT_BOLD, 22, INK);
    text->setMarginTop(4);
    chip->addView(text);
    return chip;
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
    systemBox = new brls::Box(brls::Axis::COLUMN);
    systemBox->setGrow(1);
    systemBox->setShrink(1);
    systemBox->setPadding(22, 64, 18, 64);
    systemBox->setVisibility(brls::Visibility::GONE);

    // Grade 4x2 de atalhos. Navegacao vertical por coluna.
    const int COLUMNS = 4;
    std::vector<brls::Box*> tiles;
    tiles.push_back(makeTile("Album", "capturas e videos", [this] { openAlbum(); }));
    tiles.push_back(makeTile("Controles", "parear e ordem", [this] { openControllers(); }));
    tiles.push_back(makeTile("Usuario", profileName.empty() ? "trocar perfil" : profileName,
        [this] { openUserSelector(); }));
    tiles.push_back(makeTile("Tema", darkTheme ? "escuro" : "claro", [this] { toggleTheme(); }, &themeValue));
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
    if (R_SUCCEEDED(nsInitialize()))
    {
        s64 free = 0, total = 0;
        if (R_SUCCEEDED(nsGetFreeSpaceSize(NcmStorageId_SdCard, &free))
            && R_SUCCEEDED(nsGetTotalSpaceSize(NcmStorageId_SdCard, &total)) && total > 0)
            sdFree = formatSize((uint64_t)free) + " de " + formatSize((uint64_t)total);
        if (R_SUCCEEDED(nsGetFreeSpaceSize(NcmStorageId_BuiltInUser, &free))
            && R_SUCCEEDED(nsGetTotalSpaceSize(NcmStorageId_BuiltInUser, &total)) && total > 0)
            nandFree = formatSize((uint64_t)free) + " de " + formatSize((uint64_t)total);
        nsExit();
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

    std::string netType, netSsid, netIp;
    int netStrength = 0;
    bool online     = readNetwork(netType, netSsid, netStrength, netIp);
    auto* line3     = new brls::Box(brls::Axis::ROW);
    line3->setMarginTop(16);
    if (online)
    {
        line3->addView(makeStat("REDE", netType == "Cabo" ? std::string("Cabo") : (netSsid.empty() ? netType : netSsid)));
        char signal[16];
        std::snprintf(signal, sizeof signal, "%d de 3", netStrength);
        line3->addView(makeStat("SINAL", netType == "Cabo" ? std::string("-") : std::string(signal)));
        line3->addView(makeStat("IP", netIp.empty() ? std::string("-") : netIp));
    }
    else
    {
        line3->addView(makeStat("REDE", netType.empty() ? "Sem conexao" : netType + " desconectado"));
        line3->addView(makeStat("SINAL", "-"));
        line3->addView(makeStat("IP", "-"));
    }
    panel->addView(line3);

    systemBox->addView(panel);
}

void HomeActivity::openAlbum()
{
    Result rc = albumLaShowAllAlbumFilesForHomeMenu();
    if (R_FAILED(rc))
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
    PselUserSelectionSettings settings    = {};
    PselUserSelectionSettingsForSystemService systemSettings = {};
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

void HomeActivity::toggleTheme()
{
    darkTheme = !darkTheme;
    writeDarkTheme(darkTheme);
    if (themeValue)
        themeValue->setText(darkTheme ? "escuro" : "claro");
    showToast(darkTheme ? "Tema escuro salvo. Reabra o HOME para aplicar."
                                       : "Tema claro salvo. Reabra o HOME para aplicar.");
}

void HomeActivity::closeRunningApp()
{
    AppletApplication app;
    if (R_FAILED(appletPopLaunchRequestedApplication(&app)))
    {
        showToast("Nenhum jogo em segundo plano");
        return;
    }
    appletApplicationRequestExit(&app);
    appletApplicationJoin(&app);
    appletApplicationClose(&app);
    showToast("Jogo encerrado");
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

// ------------------------------------------------------------- painel opcoes (+)

void HomeActivity::openOptions(size_t index, Tab tab)
{
    const auto& list = tab == Tab::Games ? games : homebrews;
    if (index >= list.size())
        return;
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
    if (game.icon.empty())
        icon->addView(makeLabel(game.monogram, DISPLAY, 34, nvgRGBA(255, 255, 255, 220)));
    else
    {
        auto* img = new IconView(game.icon, 10);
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

    auto* first = addMenuItem("Informacoes do software", showInfo);
    addMenuItem(isGame ? "Gerenciar software" : "Gerenciar homebrew", showManage);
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

void HomeActivity::reloadRow()
{
    if (currentTab == Tab::System)
        return;
    brls::Application::giveFocus(nullptr);
    if (currentTab == Tab::Games)
        loadGames();
    else
        loadHomebrews();
    rebuildRow();
    brls::View* first = rowBox ? rowBox->getDefaultFocus() : nullptr;
    if (first)
        brls::Application::giveFocus(first);
}

void HomeActivity::removeGame(uint64_t programId, const std::string& title, bool completely)
{
    Result rc = nsInitialize();
    if (R_SUCCEEDED(rc))
    {
        rc = completely ? nsDeleteApplicationCompletely(programId) : nsDeleteApplicationEntity(programId);
        nsExit();
    }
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
