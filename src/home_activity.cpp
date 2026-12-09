// Home do Switch Home: layout em codigo com relogio, destaque e fileira de jogos.

#include "home_activity.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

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

} // namespace

brls::View* HomeActivity::createContentView()
{
    games = {
        { "Hades", "Supergiant Games", "H", nvgRGB(0xb3, 0x31, 0x1a) },
        { "Hollow Knight", "Team Cherry", "HK", nvgRGB(0x1b, 0x24, 0x36) },
        { "Celeste", "Maddy Makes Games", "C", nvgRGB(0xc9, 0x4b, 0x8e) },
        { "Stardew Valley", "ConcernedApe", "SV", nvgRGB(0x4f, 0x7a, 0x2a) },
        { "Mario Kart 8", "Nintendo", "MK", nvgRGB(0xd9, 0x2b, 0x1e) },
        { "Zelda", "Nintendo", "Z", nvgRGB(0x2f, 0x8f, 0x86) },
        { "Splatoon 3", "Nintendo", "S3", nvgRGB(0x8a, 0x2b, 0xd9) },
        { "Animal Crossing", "Nintendo", "AC", nvgRGB(0x3b, 0x8f, 0xbf) },
    };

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

    auto addNav = [nav](const std::string& text, bool active) {
        auto* wrap = new brls::Box(brls::Axis::COLUMN);
        wrap->setMarginRight(30);
        wrap->addView(makeLabel(text, DISPLAY_BOLD, 20, active ? INK : MUTED));
        if (active)
        {
            auto* underline = new brls::Box(brls::Axis::ROW);
            underline->setHeight(4);
            underline->setMarginTop(9);
            underline->setBackgroundColor(INK);
            wrap->addView(underline);
        }
        nav->addView(wrap);
    };
    addNav("INICIO", true);
    addNav("JOGOS", false);
    addNav("CONFIGURACOES", false);
    addNav("SOBRE", false);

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
    middle->setPadding(40, 64, 0, 64);
    middle->setAlignItems(brls::AlignItems::FLEX_START);

    auto* heroText = new brls::Box(brls::Axis::COLUMN);
    heroText->setGrow(1);

    heroText->addView(makeLabel("ULTIMO JOGADO", TEXT_BOLD, 13, MUTED));
    heroTitle = makeLabel("", DISPLAY, 104, INK);
    heroTitle->setLineHeight(0.85f);
    heroTitle->setMarginTop(12);
    heroText->addView(heroTitle);
    heroStudio = makeLabel("", TEXT, 21, nvgRGBA(29, 26, 20, 184));
    heroStudio->setMarginTop(12);
    heroText->addView(heroStudio);

    auto* badges = new brls::Box(brls::Axis::ROW);
    badges->setMarginTop(24);

    auto* switchBadge = new brls::Box(brls::Axis::ROW);
    switchBadge->setPadding(8, 14, 8, 14);
    switchBadge->setCornerRadius(999);
    switchBadge->setBackgroundColor(nvgRGB(0x3f, 0xd6, 0xa3));
    switchBadge->addView(makeLabel("SWITCH", TEXT_BOLD, 13, nvgRGB(0x00, 0x26, 0x1a)));
    badges->addView(switchBadge);

    auto* hoursBadge = new brls::Box(brls::Axis::ROW);
    hoursBadge->setPadding(8, 14, 8, 14);
    hoursBadge->setMarginLeft(10);
    hoursBadge->setCornerRadius(999);
    hoursBadge->setBorderColor(nvgRGBA(29, 26, 20, 72));
    hoursBadge->setBorderThickness(1.5f);
    hoursBadge->addView(makeLabel("12,5 H", TEXT_BOLD, 13, INK));
    badges->addView(hoursBadge);

    heroText->addView(badges);
    middle->addView(heroText);

    heroCover = new brls::Box(brls::Axis::COLUMN);
    heroCover->setDimensions(160, 240);
    heroCover->setCornerRadius(10);
    heroCover->setAlignItems(brls::AlignItems::CENTER);
    heroCover->setJustifyContent(brls::JustifyContent::CENTER);
    heroMono = makeLabel("", DISPLAY, 100, nvgRGBA(255, 255, 255, 230));
    heroMono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    heroCover->addView(heroMono);
    middle->addView(heroCover);

    root->addView(middle);

    // ------------------------------------------------------------------ fileira
    auto* row = new brls::Box(brls::Axis::ROW);
    row->setHeight(160);
    row->setPaddingLeft(64);
    row->setMarginTop(20);
    row->setMarginBottom(10);
    row->setAlignItems(brls::AlignItems::CENTER);
    for (size_t i = 0; i < games.size(); i++)
        row->addView(makeCard(i));
    row->setDefaultFocusedIndex(0);
    root->addView(row);

    // --------------------------------------------------------------- faixa dicas
    auto* hints = new brls::Box(brls::Axis::ROW);
    hints->setHeight(122);
    hints->setPadding(0, 64, 0, 64);
    hints->setBackgroundColor(BAND);
    hints->setAlignItems(brls::AlignItems::CENTER);
    hints->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* hintsLeft = new brls::Box(brls::Axis::ROW);
    hintsLeft->setAlignItems(brls::AlignItems::CENTER);
    hintsLeft->addView(makeHint("A", "Jogar"));
    hintsLeft->addView(makeHint("Y", "Opcoes"));
    hintsLeft->addView(makeHint("B", "Voltar"));

    auto* hintsRight = new brls::Box(brls::Axis::ROW);
    hintsRight->setAlignItems(brls::AlignItems::CENTER);
    hintsRight->addView(makeKeyCap("L"));
    auto* rKey = makeKeyCap("R");
    rKey->setMarginLeft(6);
    hintsRight->addView(rKey);
    auto* hintsRightText = makeLabel("TROCAR DESTAQUE", TEXT_BOLD, 16, INK);
    hintsRightText->setMarginLeft(12);
    hintsRight->addView(hintsRightText);

    hints->addView(hintsLeft);
    hints->addView(hintsRight);
    root->addView(hints);

    // Estado inicial e relogio.
    updateHero(games.front());
    updateClock();
    clockTimer.setCallback([this] { updateClock(); });
    clockTimer.start(1000);

    return root;
}

brls::Box* HomeActivity::makeCard(size_t index)
{
    HomeGame game = games[index];

    auto* card = new brls::Box(brls::Axis::COLUMN);
    card->setDimensions(100, 150);
    card->setMarginRight(16);
    card->setCornerRadius(7);
    card->setBackgroundColor(game.color);
    card->setFocusable(true);
    card->setHighlightPadding(5);
    card->setHighlightCornerRadius(10);

    auto* mono = makeLabel(game.monogram, DISPLAY, 42, nvgRGBA(255, 255, 255, 220));
    mono->setGrow(1);
    mono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    mono->setVerticalAlign(brls::VerticalAlign::CENTER);
    card->addView(mono);

    auto* name = makeLabel(game.title, TEXT_BOLD, 9, nvgRGBA(255, 255, 255, 235));
    name->setMarginLeft(7);
    name->setMarginRight(7);
    name->setMarginBottom(6);
    card->addView(name);

    card->getFocusEvent()->subscribe([this, game](brls::View*) { this->updateHero(game); });
    card->registerClickAction([game](brls::View*) {
        brls::Application::notify("Abrir: " + game.title);
        return true;
    });

    return card;
}

brls::Box* HomeActivity::makeKeyCap(const std::string& key)
{
    auto* cap = new brls::Box(brls::Axis::ROW);
    cap->setDimensions(30, 30);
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

void HomeActivity::updateHero(const HomeGame& game)
{
    if (heroCover)
        heroCover->setBackgroundColor(game.color);
    if (heroMono)
        heroMono->setText(game.monogram);
    if (heroTitle)
        heroTitle->setText(upper(game.title));
    if (heroStudio)
        heroStudio->setText(game.studio);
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
