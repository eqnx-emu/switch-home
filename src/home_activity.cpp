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

namespace
{

const NVGcolor CREAM = nvgRGB(0xf4, 0xf0, 0xe6);
const NVGcolor INK   = nvgRGB(0x1d, 0x1a, 0x14);
const NVGcolor MUTED = nvgRGB(0x8a, 0x85, 0x77);
const NVGcolor BAND  = nvgRGB(0xd9, 0xd1, 0xbd);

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

brls::View* HomeActivity::createContentView()
{
    loadGames();
    loadHomebrews();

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
    headerLeft->addView(nav);
    header->addView(headerLeft);
    header->addView(new brls::Padding());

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
    rule->setBackgroundColor(nvgRGBA(29, 26, 20, 36));
    root->addView(rule);

    // ---------------------------------------------------------------- destaque
    auto* middle = new brls::Box(brls::Axis::ROW);
    middle->setGrow(1);
    middle->setPadding(24, 64, 0, 64);
    middle->setAlignItems(brls::AlignItems::FLEX_START);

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

    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);
    hintsRight->addView(makeLabel("Switch Home 0.2", TEXT_BOLD, 14, MUTED));

    hints->addView(hintsLeft);
    hints->addView(hintsRight);
    root->addView(hints);

    // Troca de aba pelos botoes L/R.
    root->registerAction("Trocar aba", brls::BUTTON_LB,
        [this](brls::View*)
        {
            switchTab(currentTab == Tab::Games ? Tab::Homebrews : Tab::Games);
            return true;
        });
    root->registerAction("Trocar aba", brls::BUTTON_RB,
        [this](brls::View*)
        {
            switchTab(currentTab == Tab::Games ? Tab::Homebrews : Tab::Games);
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
    else
        navHomebrewsItem = { wrap, label, underline };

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

    if (navGamesItem.label)
        navGamesItem.label->setTextColor(tab == Tab::Games ? INK : MUTED);
    if (navGamesItem.underline)
        navGamesItem.underline->setVisibility(tab == Tab::Games ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
    if (navHomebrewsItem.label)
        navHomebrewsItem.label->setTextColor(tab == Tab::Homebrews ? INK : MUTED);
    if (navHomebrewsItem.underline)
        navHomebrewsItem.underline->setVisibility(tab == Tab::Homebrews ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);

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
}
