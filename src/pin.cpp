// PIN da tela de bloqueio e dos Ajustes (item 7).

#include "pin.hpp"
#include "config.hpp"
#include "system_applet.hpp"
#include "ui.hpp"
#include "i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <switch.h>

using namespace ui;

namespace pin
{

namespace
{
const char* KEY          = "lock_pin";
const char* KEY_SETTINGS = "lock_pin_settings";
const int MAX_FAILS      = 5;
const int WAIT_SECONDS   = 30;
const NVGcolor RED       = nvgRGB(0xc0, 0x39, 0x2b);

int fails         = 0;
uint64_t waitFrom = 0; // tick em que a espera de 30 s comecou (0 = sem espera)

std::string hashOf(const std::string& digits)
{
    std::string salted = "switch-home-pin|" + digits;
    u8 hash[SHA256_HASH_SIZE];
    sha256CalculateHash(hash, salted.data(), salted.size());
    std::string out;
    char hex[3];
    for (u8 byte : hash)
    {
        std::snprintf(hex, sizeof hex, "%02x", byte);
        out += hex;
    }
    return out;
}

// "6:abc..." -> tamanho 6 e o hash. false se a linha estiver estragada.
bool parse(int& len, std::string& hash)
{
    std::string value = config::get(KEY);
    size_t colon      = value.find(':');
    if (colon == std::string::npos || colon == 0)
        return false;
    len  = std::atoi(value.substr(0, colon).c_str());
    hash = value.substr(colon + 1);
    return len >= 4 && len <= 8 && hash.size() == SHA256_HASH_SIZE * 2;
}
} // namespace

bool isSet()
{
    int len;
    std::string hash;
    return parse(len, hash);
}

int length()
{
    int len;
    std::string hash;
    return parse(len, hash) ? len : 0;
}

bool matches(const std::string& digits)
{
    int len;
    std::string hash;
    return parse(len, hash) && (int)digits.size() == len && hashOf(digits) == hash;
}

void save(const std::string& digits)
{
    config::set(KEY, std::to_string(digits.size()) + ":" + hashOf(digits));
}

void clear()
{
    config::Batch batch;
    config::set(KEY, "");
    config::setBool(KEY_SETTINGS, false);
}

bool askInSettings() { return isSet() && config::getBool(KEY_SETTINGS, false); }

void setAskInSettings(bool on) { config::setBool(KEY_SETTINGS, on); }

int waitSeconds()
{
    if (!waitFrom)
        return 0;
    uint64_t passed = (armGetSystemTick() - waitFrom) / armGetSystemTickFreq();
    if (passed >= (uint64_t)WAIT_SECONDS)
    {
        waitFrom = 0;
        return 0;
    }
    return WAIT_SECONDS - (int)passed;
}

int registerFailure()
{
    fails++;
    sysapp::log("pin: errado (%d seguidos)", fails);
    if (fails >= MAX_FAILS)
    {
        fails    = 0;
        waitFrom = armGetSystemTick();
        return 0;
    }
    return MAX_FAILS - fails;
}

void registerSuccess() { fails = 0; }

// ------------------------------------------------------------------ bolinhas

class PinDots : public brls::View
{
  public:
    PinDots() { setDimensions(8 * 22 + 7 * 18, 30); }

    int slots   = 4;
    int filled  = 0;
    bool error  = false;
    uint64_t shakeFrom = 0;

    void shake()
    {
        shakeFrom = armGetSystemTick();
        brls::Application::requestFrame();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float offset = 0;
        if (shakeFrom)
        {
            float ms = armTicksToNs(armGetSystemTick() - shakeFrom) / 1000000.0f;
            if (ms < 360)
            {
                offset = std::sin(ms / 360.0f * NVG_PI * 6) * 10 * (1 - ms / 360.0f);
                brls::Application::requestFrame();
            }
            else
                shakeFrom = 0;
        }
        const float size = 22, gap = 18;
        float total      = slots * size + (slots - 1) * gap;
        float startX     = x + (width - total) / 2 + offset;
        NVGcolor color   = error ? RED : INK;
        for (int i = 0; i < slots; i++)
        {
            float cx = startX + i * (size + gap) + size / 2;
            float cy = y + height / 2;
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, size / 2 - 1.5f);
            if (i < filled)
            {
                nvgFillColor(vg, a(color));
                nvgFill(vg);
            }
            nvgStrokeColor(vg, a(color));
            nvgStrokeWidth(vg, 3);
            nvgStroke(vg);
        }
    }
};

// ------------------------------------------------------------------ caixa

PinPad::PinPad(Mode mode, const std::string& subtitle)
    : brls::Box(brls::Axis::COLUMN)
    , mode(mode)
{
    setWidth(420);
    setPadding(28, 34, 30, 34);
    setCornerRadius(18);
    setBackgroundColor(SURFACE);

    title = makeLabel(tr(mode == Mode::Check ? "DIGITE O PIN" : "NOVO PIN"), DISPLAY_BOLD, 34, INK);
    addView(title);
    auto* sub = makeLabel(subtitle, TEXT, 17, MUTED);
    sub->setMarginTop(4);
    addView(sub);

    dots = new PinDots();
    dots->setWidth(352);
    dots->setMarginTop(22);
    dots->setMarginBottom(14);
    addView(dots);

    message = makeLabel(" ", TEXT_BOLD, 17, MUTED);
    message->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    message->setWidth(352);
    message->setMarginBottom(12);
    addView(message);

    static const char* names[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Apagar", "0", "OK" };
    static const int values[12]  = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11 };
    for (int r = 0; r < 4; r++)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        if (r)
            row->setMarginTop(10);
        for (int c = 0; c < 3; c++)
        {
            int i      = r * 3 + c;
            bool small = values[i] >= 10;
            auto* key  = new brls::Box(brls::Axis::ROW);
            key->setDimensions(110, 62);
            key->setCornerRadius(12);
            key->setBackgroundColor(CREAM);
            key->setAlignItems(brls::AlignItems::CENTER);
            key->setJustifyContent(brls::JustifyContent::CENTER);
            key->setFocusable(true);
            key->setHighlightCornerRadius(14);
            key->setHideHighlightBackground(true);
            auto* label = makeLabel(tr(names[i]), TEXT_BOLD, small ? 17 : 28, small ? MUTED : INK);
            label->setHorizontalAlign(brls::HorizontalAlign::CENTER);
            key->addView(label);
            int value = values[i];
            key->registerClickAction(
                [this, value](brls::View*)
                {
                    press(value);
                    return true;
                });
            key->addGestureRecognizer(new brls::TapGestureRecognizer(key));
            keys[i] = key;
            row->addView(key);
        }
        if (r == 1)
            row->setDefaultFocusedIndex(1); // comeca no 5, no meio da grade
        addView(row);
        if (r == 1)
            setDefaultFocusedIndex((int)getChildren().size() - 1);
    }
    // Direcional anda pela grade (o borealis iria para o primeiro da linha de baixo).
    for (int i = 0; i < 12; i++)
    {
        int r = i / 3, c = i % 3;
        if (c > 0)
            keys[i]->setCustomNavigationRoute(brls::FocusDirection::LEFT, keys[i - 1]);
        if (c < 2)
            keys[i]->setCustomNavigationRoute(brls::FocusDirection::RIGHT, keys[i + 1]);
        if (r > 0)
            keys[i]->setCustomNavigationRoute(brls::FocusDirection::UP, keys[i - 3]);
        if (r < 3)
            keys[i]->setCustomNavigationRoute(brls::FocusDirection::DOWN, keys[i + 3]);
    }

    updateDots();
    waitTimer.setCallback([this] { updateWait(); });
    updateWait();
}

PinPad::~PinPad() { waitTimer.stop(); }

int PinPad::maxDigits() const
{
    if (mode == Mode::Check)
        return std::max(4, length());
    if (!firstEntry.empty())
        return (int)firstEntry.size();
    return 8;
}

void PinPad::updateDots()
{
    if (mode == Mode::Check)
        dots->slots = std::max(4, length());
    else if (!firstEntry.empty())
        dots->slots = (int)firstEntry.size();
    else
        dots->slots = std::max(4, std::min(8, (int)digits.size() + (digits.size() < 8 ? 1 : 0)));
    dots->filled = errorShown ? dots->slots : (int)digits.size();
    dots->error  = errorShown;
    brls::Application::requestFrame();
}

void PinPad::showError(const std::string& text)
{
    message->setText(text);
    message->setTextColor(RED);
    errorShown = true;
    digits.clear();
    updateDots();
    dots->shake();
}

void PinPad::showInfo(const std::string& text)
{
    message->setText(text.empty() ? " " : text);
    message->setTextColor(MUTED);
}

void PinPad::updateWait()
{
    int left = waitSeconds();
    if (left <= 0)
    {
        waitTimer.stop();
        if (message && errorShown && waitShown)
        {
            errorShown = false;
            waitShown = false;
            showInfo(tr("Pode tentar de novo."));
            updateDots();
        }
        return;
    }
    message->setText(i18n::format(tr("Muitas tentativas. Espere %d s."), left));
    waitShown = true;
    message->setTextColor(RED);
    errorShown = true;
    updateDots();
    waitTimer.start(1000);
}

void PinPad::reset()
{
    digits.clear();
    firstEntry.clear();
    errorShown = false;
    if (mode == Mode::Create)
        title->setText(tr("NOVO PIN"));
    showInfo("");
    updateDots();
    updateWait();
}

void PinPad::erase()
{
    if (waitSeconds() > 0)
        return;
    if (errorShown)
    {
        errorShown = false;
        showInfo("");
    }
    else if (!digits.empty())
        digits.pop_back();
    updateDots();
}

void PinPad::press(int key)
{
    if (canType && !canType())
        return;
    if (key == 10)
        erase();
    else if (key == 11)
        submit();
    else
        typeDigit(key);
}

void PinPad::typeDigit(int digit)
{
    if (waitSeconds() > 0)
        return;
    if (errorShown)
    {
        errorShown = false;
        showInfo("");
    }
    if ((int)digits.size() >= maxDigits())
        return;
    digits += (char)('0' + digit);
    updateDots();
    // Confere sozinho ao completar: o tamanho do PIN salvo, ou o da confirmacao.
    if ((mode == Mode::Check && (int)digits.size() == length())
        || (mode == Mode::Create && !firstEntry.empty() && digits.size() == firstEntry.size()))
        submit();
}

void PinPad::submit()
{
    if (waitSeconds() > 0 || errorShown)
        return;
    if (mode == Mode::Check)
    {
        if (digits.empty())
            return;
        if (matches(digits))
        {
            registerSuccess();
            std::string ok = digits;
            digits.clear();
            updateDots();
            if (onDone)
                onDone(ok);
            return;
        }
        int left = registerFailure();
        if (left == 0)
        {
            showError(" ");
            updateWait();
            return;
        }
        showError(i18n::format(tr(left == 1 ? "PIN errado. Mais %d tentativa antes de esperar 30 s."
                                            : "PIN errado. Mais %d tentativas antes de esperar 30 s."),
            left));
        return;
    }

    // Criar: 4 a 8 numeros, depois confirma.
    if (firstEntry.empty())
    {
        if (digits.size() < 4)
        {
            showInfo(tr("Use de 4 a 8 numeros."));
            return;
        }
        firstEntry = digits;
        digits.clear();
        title->setText(tr("CONFIRME O PIN"));
        showInfo(tr("Digite o mesmo PIN de novo."));
        updateDots();
        return;
    }
    if (digits != firstEntry)
    {
        firstEntry.clear();
        title->setText(tr("NOVO PIN"));
        showError(tr("Os PINs nao batem. Comece de novo."));
        return;
    }
    std::string created = digits;
    digits.clear();
    if (onDone)
        onDone(created);
}

// ------------------------------------------------------------------ tela cheia

PinPromptActivity::PinPromptActivity(PinPad::Mode mode, const std::string& heading, const std::string& subtitle,
    std::function<void(bool, const std::string&)> onResult)
    : mode(mode)
    , heading(heading)
    , subtitle(subtitle)
    , onResult(std::move(onResult))
{
}

void PinPromptActivity::finish(bool ok, const std::string& digits)
{
    if (finished)
        return;
    finished     = true;
    auto handler = onResult;
    brls::Application::popActivity(brls::TransitionAnimation::FADE,
        [handler, ok, digits]
        {
            if (handler)
                brls::sync([handler, ok, digits] { handler(ok, digits); });
        });
}

brls::View* PinPromptActivity::createContentView()
{
    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(92);
    top->setPadding(0, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::CENTER);
    top->addView(makeLabel(tr(heading), DISPLAY, 44, INK));
    root->addView(top);

    auto* middle = new brls::Box(brls::Axis::ROW);
    middle->setGrow(1);
    middle->setAlignItems(brls::AlignItems::CENTER);
    middle->setJustifyContent(brls::JustifyContent::CENTER);
    auto* pad = new PinPad(mode, tr(subtitle));
    pad->onDone = [this](const std::string& digits) { finish(true, digits); };
    middle->addView(pad);
    root->addView(middle);

    auto* band = new brls::Box(brls::Axis::ROW);
    band->setHeight(72);
    band->setPadding(0, 64, 0, 64);
    band->setBackgroundColor(BAND);
    band->setAlignItems(brls::AlignItems::CENTER);
    band->setJustifyContent(brls::JustifyContent::FLEX_END);
    auto* digitHint = touchHint("A", makeLabel(tr("Digitar"), TEXT_BOLD, 19, INK), 10);
    band->addView(digitHint);
    auto* backHint = touchHint("B", makeLabel(tr("Apagar / Voltar"), TEXT_BOLD, 19, INK), 10);
    backHint->setMarginLeft(28);
    band->addView(backHint);
    root->addView(band);

    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [this, pad](brls::View*)
        {
            if (pad->empty() || waitSeconds() > 0)
                finish(false, "");
            else
                pad->erase();
            return true;
        });
    return root;
}

} // namespace pin
