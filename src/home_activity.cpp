// Home do Switch Home: lista real de jogos (ns), homebrews (.nro) e abas.

#include "home_activity.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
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

} // namespace

HomeActivity::HomeActivity()
{
    darkTheme = readDarkTheme();
    applyTheme(darkTheme);

#ifdef __SWITCH__
    if (R_SUCCEEDED(psmInitialize()))
        psmReady = true;
#endif
}

HomeActivity::~HomeActivity()
{
    if (psmReady)
        psmExit();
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
    header->setPadding(34, 64, 0, 64);
    header->setAlignItems(brls::AlignItems::FLEX_START);

    auto* headerLeft = new brls::Box(brls::Axis::COLUMN);
    headerLeft->addView(makeLabel("SWITCH HOME", DISPLAY_BOLD, 20, INK));

    auto* nav = new brls::Box(brls::Axis::ROW);
    nav->setMarginTop(14);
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
    avatarBox->setDimensions(42, 42);
    avatarBox->setCornerRadius(21);
    avatarBox->setClipsToBounds(true);
    avatarBox->setBackgroundColor(colorFor(std::hash<std::string> {}(profileName)));
    avatarBox->setAlignItems(brls::AlignItems::CENTER);
    avatarBox->setJustifyContent(brls::JustifyContent::CENTER);
    avatarMono = makeLabel(profileName.empty() ? "?" : initials(profileName), DISPLAY_BOLD, 18,
        nvgRGBA(255, 255, 255, 230));
    avatarMono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    avatarBox->addView(avatarMono);
    avatarImage = new brls::Image();
    avatarImage->setDimensions(42, 42);
    avatarImage->setScalingType(brls::ImageScalingType::FILL);
    avatarImage->setVisibility(brls::Visibility::GONE);
    avatarBox->addView(avatarImage);
    profileBox->addView(avatarBox);

    auto* profileText = new brls::Box(brls::Axis::COLUMN);
    profileText->setMarginLeft(10);
    profileLabel = makeLabel(profileName.empty() ? "Usuario" : profileName, TEXT_BOLD, 16, INK);
    batteryLabel = makeLabel("", TEXT, 12, MUTED);
    batteryLabel->setMarginTop(3);
    profileText->addView(profileLabel);
    profileText->addView(batteryLabel);
    profileBox->addView(profileText);
    header->addView(profileBox);

    if (!avatar.empty())
    {
        avatarImage->setImageFromMem(avatar.data(), (int)avatar.size());
        avatarImage->setVisibility(brls::Visibility::VISIBLE);
    }

    auto* clockBox = new brls::Box(brls::Axis::COLUMN);
    clockBox->setAlignItems(brls::AlignItems::FLEX_END);
    clockLabel = makeLabel("--:--", DISPLAY_BOLD, 44, INK);
    clockLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dateLabel = makeLabel("", TEXT_BOLD, 13, MUTED);
    dateLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dateLabel->setMarginTop(8);
    clockBox->addView(clockLabel);
    clockBox->addView(dateLabel);
    header->addView(clockBox);

    root->addView(header);

    auto* rule = new brls::Box(brls::Axis::ROW);
    rule->setHeight(1);
    rule->setMarginTop(18);
    rule->setMarginLeft(64);
    rule->setMarginRight(64);
    rule->setBackgroundColor(nvgRGBAf(INK.r, INK.g, INK.b, 0.14f));
    root->addView(rule);

    // ---------------------------------------------------------------- destaque
    auto* middle = new brls::Box(brls::Axis::ROW);
    middle->setGrow(1);
    middle->setPadding(24, 64, 0, 64);
    middle->setAlignItems(brls::AlignItems::FLEX_START);
    heroSection = middle;

    auto* heroText = new brls::Box(brls::Axis::COLUMN);
    heroText->setGrow(1);

    heroEyebrow = makeLabel("JOGO SELECIONADO", TEXT_BOLD, 13, MUTED);
    heroText->addView(heroEyebrow);
    heroTitle = makeLabel("", DISPLAY, 88, INK);
    heroTitle->setLineHeight(0.85f);
    heroTitle->setMarginTop(12);
    heroText->addView(heroTitle);
    heroStudio = makeLabel("", TEXT, 21, nvgRGBA(29, 26, 20, 184));
    heroStudio->setMarginTop(12);
    heroText->addView(heroStudio);
    middle->addView(heroText);

    heroCover = new brls::Box(brls::Axis::COLUMN);
    heroCover->setDimensions(220, 220);
    heroCover->setCornerRadius(10);
    heroCover->setClipsToBounds(true);
    heroCover->setAlignItems(brls::AlignItems::CENTER);
    heroCover->setJustifyContent(brls::JustifyContent::CENTER);
    heroMono = makeLabel("", DISPLAY, 100, nvgRGBA(255, 255, 255, 230));
    heroMono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    heroCover->addView(heroMono);
    heroImage = new brls::Image();
    heroImage->setDimensions(220, 220);
    heroImage->setScalingType(brls::ImageScalingType::FILL);
    heroImage->setVisibility(brls::Visibility::GONE);
    heroCover->addView(heroImage);
    middle->addView(heroCover);

    root->addView(middle);

    // ------------------------------------------------------------------ fileira
    auto* scroll = new brls::HScrollingFrame();
    scroll->setHeight(180);
    scroll->setPaddingLeft(64);
    scroll->setPaddingRight(64);
    scroll->setMarginTop(8);
    rowBox = new brls::Box(brls::Axis::ROW);
    rowBox->setHeight(160);
    rowBox->setAlignItems(brls::AlignItems::CENTER);
    scroll->setContentView(rowBox);
    root->addView(scroll);
    rowScroll = scroll;

    // ---------------------------------------------------------------- aba sistema
    buildSystemTab();
    root->addView(systemBox);

    // --------------------------------------------------------------- faixa dicas
    auto* hints = new brls::Box(brls::Axis::ROW);
    hints->setHeight(122);
    hints->setPadding(0, 64, 0, 64);
    hints->setBackgroundColor(BAND);
    hints->setAlignItems(brls::AlignItems::CENTER);
    hints->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* hintsLeft = new brls::Box(brls::Axis::ROW);
    hintsLeft->setAlignItems(brls::AlignItems::CENTER);
    hintsLeft->addView(makeHint("A", "Abrir"));
    hintsLeft->addView(makeHint("L/R", "Trocar aba"));
    hintsLeft->addView(makeHint("Y", "Sistema"));

    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);
    hintsRight->addView(makeLabel("Switch Home 0.3", TEXT_BOLD, 14, MUTED));

    hints->addView(hintsLeft);
    hints->addView(hintsRight);
    root->addView(hints);

    auto cycleTab = [this](brls::View*)
    {
        if (currentTab == Tab::Games)
            switchTab(Tab::Homebrews);
        else if (currentTab == Tab::Homebrews)
            switchTab(Tab::System);
        else
            switchTab(Tab::Games);
        return true;
    };
    root->registerAction("Trocar aba", brls::BUTTON_LB, cycleTab);
    root->registerAction("Trocar aba", brls::BUTTON_RB, cycleTab);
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

    rebuildRow();
    updateClock();
    clockTimer.setCallback([this] { updateClock(); });
    clockTimer.start(1000);

    return root;
}

brls::Box* HomeActivity::makeNavItem(const std::string& text, Tab tab)
{
    auto* wrap = new brls::Box(brls::Axis::COLUMN);
    wrap->setMarginRight(30);
    wrap->setFocusable(true);
    wrap->setHideHighlight(true);

    bool active = (tab == currentTab);
    auto* label = makeLabel(text, DISPLAY_BOLD, 20, active ? INK : MUTED);
    wrap->addView(label);

    auto* underline = new brls::Box(brls::Axis::ROW);
    underline->setHeight(4);
    underline->setMarginTop(9);
    underline->setBackgroundColor(INK);
    underline->setVisibility(active ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    wrap->addView(underline);

    wrap->registerClickAction(
        [this, tab](brls::View*)
        {
            switchTab(tab);
            return true;
        });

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
    card->setWidth(108);
    card->setHeight(144);
    card->setMarginRight(16);
    card->setFocusable(true);
    card->setHighlightPadding(5);
    card->setHighlightCornerRadius(10);

    auto* cover = new brls::Box(brls::Axis::COLUMN);
    cover->setDimensions(108, 108);
    cover->setCornerRadius(8);
    cover->setBackgroundColor(game.color);
    cover->setClipsToBounds(true);
    cover->setAlignItems(brls::AlignItems::CENTER);
    cover->setJustifyContent(brls::JustifyContent::CENTER);

    auto* mono = makeLabel(game.monogram, DISPLAY, 40, nvgRGBA(255, 255, 255, 210));
    mono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    cover->addView(mono);

    if (!game.icon.empty())
    {
        auto* img = new brls::Image();
        img->setDimensions(108, 108);
        img->setScalingType(brls::ImageScalingType::FILL);
        img->setImageFromMem(game.icon.data(), (int)game.icon.size());
        cover->addView(img);
    }
    card->addView(cover);

    auto* name = makeLabel(game.title, TEXT_BOLD, 10, INK);
    name->setWidth(108);
    name->setMarginTop(6);
    card->addView(name);

    card->getFocusEvent()->subscribe(
        [this, index, tab](brls::View*)
        {
            const auto& list = tab == Tab::Games ? games : homebrews;
            if (index < list.size())
                updateHero(list[index]);
        });
    card->registerClickAction(
        [this, index, tab](brls::View*)
        {
            const auto& list = tab == Tab::Games ? games : homebrews;
            if (index < list.size())
                launch(list[index]);
            return true;
        });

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
    hint->addView(makeKeyCap(key));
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
            brls::Application::notify("Abrir NRO so funciona a partir do hbmenu");
            return;
        }
        if (R_FAILED(envSetNextLoad(game.nroPath.c_str(), game.nroPath.c_str())))
        {
            brls::Application::notify("Falha ao preparar " + game.title);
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
        brls::Application::notify(msg);
    }
}

void HomeActivity::loadGames()
{
    games.clear();
    if (R_FAILED(nsInitialize()))
        return;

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

                size_t iconOffset = offsetof(NsApplicationControlData, icon);
                if (actual > iconOffset)
                    game.icon.assign(control->icon, control->icon + (actual - iconOffset));

                games.push_back(std::move(game));
            }
            std::free(control);
        }
    }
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
    std::snprintf(text, sizeof text, "%u%%%s", (unsigned)percentage, charging ? " carregando" : "");
    batteryLabel->setText(text);
#else
    batteryLabel->setText("");
#endif
}

void HomeActivity::loadProfile()
{
#ifdef __SWITCH__
    Result rc = accountInitialize(AccountServiceType_System);
    if (R_FAILED(rc))
        rc = accountInitialize(AccountServiceType_Application);
    if (R_FAILED(rc))
        return;

    AccountUid uid;
    if (R_SUCCEEDED(accountGetLastOpenedUser(&uid)) && accountUidIsValid(&uid))
    {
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

brls::Box* HomeActivity::makeActionRow(const std::string& title, const std::string& value,
    std::function<void()> action, bool focusable, brls::Label** valueOut)
{
    auto* row = new brls::Box(brls::Axis::ROW);
    row->setHeight(62);
    row->setPadding(0, 20, 0, 20);
    row->setMarginBottom(10);
    row->setCornerRadius(10);
    row->setBackgroundColor(SURFACE);
    row->setAlignItems(brls::AlignItems::CENTER);
    row->setFocusable(focusable);
    if (focusable)
    {
        row->setHighlightPadding(4);
        row->setHighlightCornerRadius(12);
    }

    row->addView(makeLabel(title, TEXT_BOLD, 18, INK));
    row->addView(new brls::Padding());
    auto* valueLabel = makeLabel(value, TEXT, 14, MUTED);
    valueLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    row->addView(valueLabel);
    if (valueOut)
        *valueOut = valueLabel;

    if (action)
        row->registerClickAction(
            [action](brls::View*)
            {
                action();
                return true;
            });

    return row;
}

void HomeActivity::buildSystemTab()
{
    systemBox = new brls::Box(brls::Axis::COLUMN);
    systemBox->setGrow(1);
    systemBox->setPadding(24, 64, 16, 64);
    systemBox->setVisibility(brls::Visibility::GONE);

    auto* heading = makeLabel("SISTEMA", DISPLAY_BOLD, 34, INK);
    heading->setMarginBottom(14);
    systemBox->addView(heading);

    auto add = [this](brls::Box* row)
    {
        systemBox->addView(row);
        if (!systemFirstRow && row->isFocusable())
            systemFirstRow = row;
    };

    add(makeActionRow("Album", "capturas de tela e video", [this] { openAlbum(); }, true));
    add(makeActionRow("Controles", "conexao e grips", [this] { openControllers(); }, true));
    add(makeActionRow("Trocar usuario", profileName.empty() ? "selecionar perfil" : profileName,
        [this] { openUserSelector(); }, true));
    add(makeActionRow("Tema", darkTheme ? "Escuro" : "Claro", [this] { toggleTheme(); }, true, &themeValue));
    add(makeActionRow("Encerrar jogo aberto", "fecha o app em segundo plano", [this] { closeRunningApp(); }, true));
    add(makeActionRow("Dormir", "pausa o console", [this] { doSleep(); }, true));
    add(makeActionRow("Reiniciar", "pede confirmacao", [this] { confirmPower(true); }, true));
    add(makeActionRow("Desligar", "pede confirmacao", [this] { confirmPower(false); }, true));

    std::string console = "Switch";
#ifdef __SWITCH__
    if (R_SUCCEEDED(setInitialize()))
    {
        SetSysFirmwareVersion firmware = {};
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&firmware)))
            console = std::string("Atmosphere ") + firmware.display_version;

        SetSysDeviceNickName nickname = {};
        if (R_SUCCEEDED(setGetDeviceNickname(&nickname)) && nickname.nickname[0] != '\0')
            console += std::string(" - ") + nickname.nickname;

        SetSysSerialNumber serial = {};
        if (R_SUCCEEDED(setsysGetSerialNumber(&serial)) && serial.number[0] != '\0')
            console += std::string(" (") + serial.number + ")";
        setExit();
    }
#endif
    add(makeActionRow("Console", console, nullptr, false));
}

void HomeActivity::openAlbum()
{
    Result rc = albumLaShowAllAlbumFilesForHomeMenu();
    if (R_FAILED(rc))
        brls::Application::notify("Album indisponivel agora");
}

void HomeActivity::openControllers()
{
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);
    HidLaControllerSupportResultInfo info = {};
    Result rc = hidLaShowControllerSupportForSystem(&info, &arg, false);
    if (R_FAILED(rc))
        brls::Application::notify("Controles indisponiveis agora");
}

void HomeActivity::openUserSelector()
{
    PselUserSelectionSettings settings    = {};
    PselUserSelectionSettingsForSystemService systemSettings = {};
    AccountUid selected = {};
    Result rc = pselShowUserSelectorForLauncher(&selected, &settings, 0);
    if (R_FAILED(rc))
    {
        brls::Application::notify("Selecao de usuario indisponivel agora");
        return;
    }

    loadProfile();
    if (profileLabel)
        profileLabel->setText(profileName.empty() ? "Usuario" : profileName);
    if (avatarImage && !avatar.empty())
    {
        avatarImage->setImageFromMem(avatar.data(), (int)avatar.size());
        avatarImage->setVisibility(brls::Visibility::VISIBLE);
    }
}

void HomeActivity::toggleTheme()
{
    darkTheme = !darkTheme;
    writeDarkTheme(darkTheme);
    if (themeValue)
        themeValue->setText(darkTheme ? "Escuro" : "Claro");
    brls::Application::notify(darkTheme ? "Tema escuro salvo. Reabra o HOME para aplicar."
                                       : "Tema claro salvo. Reabra o HOME para aplicar.");
}

void HomeActivity::closeRunningApp()
{
    AppletApplication app;
    if (R_FAILED(appletPopLaunchRequestedApplication(&app)))
    {
        brls::Application::notify("Nenhum jogo em segundo plano");
        return;
    }
    appletApplicationRequestExit(&app);
    appletApplicationJoin(&app);
    appletApplicationClose(&app);
    brls::Application::notify("Jogo encerrado");
}

void HomeActivity::doSleep()
{
    if (R_FAILED(appletStartSleepSequence(true)))
        brls::Application::notify("Nao foi possivel dormir agora");
}

void HomeActivity::doReboot()
{
    if (R_FAILED(appletStartRebootSequence()))
    {
        if (R_SUCCEEDED(spsmInitialize()))
        {
            spsmShutdown(true);
            spsmExit();
        }
        else
            brls::Application::notify("Reinicio indisponivel agora");
    }
}

void HomeActivity::doShutdown()
{
    if (R_FAILED(appletStartShutdownSequence()))
    {
        if (R_SUCCEEDED(spsmInitialize()))
        {
            spsmShutdown(false);
            spsmExit();
        }
        else
            brls::Application::notify("Desligamento indisponivel agora");
    }
}

void HomeActivity::confirmPower(bool reboot)
{
    auto* dialog = new brls::Dialog(reboot ? "Reiniciar o console?" : "Desligar o console?");
    dialog->addButton("Cancelar", [] {});
    dialog->addButton(reboot ? "Reiniciar" : "Desligar",
        [this, reboot]
        {
            if (reboot)
                doReboot();
            else
                doShutdown();
        });
    dialog->open();
}
