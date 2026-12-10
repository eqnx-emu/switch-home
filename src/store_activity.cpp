// Homebrews > Loja: grade com 8 cartoes fixos (so os textos e icones trocam ao rolar,
// para caber no heap pequeno da HOME), detalhes do app e instalacao pela libget.

#include "store_activity.hpp"
#include "i18n.hpp"
#include "settings_activity.hpp"
#include "system_applet.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <borealis/extern/nanovg/stb_image.h> // so declaracoes (a implementacao vem do nanovg.c)

using namespace ui;

namespace
{
const NVGcolor RED = nvgRGB(0xd9, 0x2b, 0x1e);

const char* CATEGORY_NAMES[] = { "Todos", "Jogos", "Emuladores", "Ferramentas", "Avancado", "Atualizar" };
const char* CATEGORY_KEYS[]  = { "", "game", "emu", "tool", "advanced", "" };
const int CATEGORY_COUNT     = 6;
const int CATEGORY_UPDATES   = 5;

const char* SORT_NAMES[] = { "mais baixados primeiro", "atualizados recentemente primeiro", "de A a Z" };

const char* MONTHS_PT[12] = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
const char* MONTHS_EN[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

std::string lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return value;
}

NVGcolor colorOf(const std::string& name) { return colorFor((uint64_t)std::hash<std::string>()(name)); }

// 48210 -> "48 mil" / "48K".
std::string formatCount(uint32_t value)
{
    char text[32];
    bool en = i18n::english();
    if (value < 1000)
        std::snprintf(text, sizeof text, "%u", (unsigned)value);
    else if (value < 1000000)
        std::snprintf(text, sizeof text, en ? "%uK" : "%u mil", (unsigned)(value / 1000));
    else
    {
        std::snprintf(text, sizeof text, en ? "%.1fM" : "%.1f mi", value / 1000000.0);
        if (!en)
            for (char* c = text; *c; c++)
                if (*c == '.')
                    *c = ',';
    }
    return text;
}

// aaaammdd -> "12 mar 2025" / "Mar 12, 2025".
std::string formatDay(int key)
{
    int y = key / 10000, m = (key / 100) % 100, d = key % 100;
    if (key <= 0 || m < 1 || m > 12)
        return "-";
    char text[32];
    if (i18n::english())
        std::snprintf(text, sizeof text, "%s %d, %d", MONTHS_EN[m - 1], d, y);
    else
        std::snprintf(text, sizeof text, "%d %s %d", d, MONTHS_PT[m - 1], y);
    return text;
}

// Texto longo cortado numa palavra, com reticencias.
std::string clip(const std::string& text, size_t max)
{
    if (text.size() <= max)
        return text;
    size_t cut = text.rfind(' ', max);
    if (cut == std::string::npos || cut < max / 2)
        cut = max;
    // Nao corta no meio de um caractere UTF-8.
    while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80)
        cut--;
    return text.substr(0, cut) + "\xE2\x80\xA6";
}

// ---------------------------------------------------------------- imagens

struct Pixels
{
    std::shared_ptr<unsigned char> data;
    int width  = 0;
    int height = 0;
};

// Reduz para caber em maxSide (media de cada bloco). Libera com free().
unsigned char* shrink(const unsigned char* src, int width, int height, int maxSide, int& outW, int& outH)
{
    float scale = (float)maxSide / (float)std::max(width, height);
    outW        = std::max(1, (int)((float)width * scale + 0.5f));
    outH        = std::max(1, (int)((float)height * scale + 0.5f));
    auto* dst   = (unsigned char*)std::malloc((size_t)outW * outH * 4);
    if (!dst)
        return nullptr;
    for (int y = 0; y < outH; y++)
    {
        int y0 = y * height / outH;
        int y1 = std::max(y0 + 1, (y + 1) * height / outH);
        for (int x = 0; x < outW; x++)
        {
            int x0 = x * width / outW;
            int x1 = std::max(x0 + 1, (x + 1) * width / outW);
            uint32_t sum[4] = {}, count = 0;
            for (int sy = y0; sy < y1; sy++)
            {
                const unsigned char* p = src + ((size_t)sy * width + x0) * 4;
                for (int sx = x0; sx < x1; sx++, p += 4, count++)
                    for (int c = 0; c < 4; c++)
                        sum[c] += p[c];
            }
            unsigned char* out = dst + ((size_t)y * outW + x) * 4;
            for (int c = 0; c < 4; c++)
                out[c] = (unsigned char)(sum[c] / count);
        }
    }
    return dst;
}

Pixels finish(unsigned char* data, int width, int height, int maxSide)
{
    Pixels out;
    if (!data)
        return out;
    if (width > maxSide || height > maxSide)
    {
        int w = 0, h = 0;
        unsigned char* small = shrink(data, width, height, maxSide, w, h);
        stbi_image_free(data);
        if (!small)
            return out;
        out.data.reset(small, [](unsigned char* p) { std::free(p); });
        out.width  = w;
        out.height = h;
        return out;
    }
    out.data.reset(data, [](unsigned char* p) { stbi_image_free(p); });
    out.width  = width;
    out.height = height;
    return out;
}

// Imagens maiores que 1920x1080 sao recusadas antes de decodificar (heap pequeno).
Pixels decodeFile(const std::string& path, int maxSide)
{
    int w = 0, h = 0, comp = 0;
    if (!stbi_info(path.c_str(), &w, &h, &comp) || w <= 0 || h <= 0 || w > 1920 || h > 1080)
        return {};
    int width = 0, height = 0;
    unsigned char* data = stbi_load(path.c_str(), &width, &height, nullptr, 4);
    return finish(data, width, height, maxSide);
}

Pixels decodeMemory(const std::string& bytes, int maxSide)
{
    int w = 0, h = 0, comp = 0;
    auto* raw = (const unsigned char*)bytes.data();
    if (bytes.empty() || !stbi_info_from_memory(raw, (int)bytes.size(), &w, &h, &comp) || w <= 0 || h <= 0
        || w > 1920 || h > 1080)
        return {};
    int width = 0, height = 0;
    unsigned char* data = stbi_load_from_memory(raw, (int)bytes.size(), &width, &height, nullptr, 4);
    return finish(data, width, height, maxSide);
}

int makeTexture(const Pixels& pixels)
{
    if (!pixels.data)
        return 0;
    return nvgCreateImageRGBA(brls::Application::getNVGContext(), pixels.width, pixels.height, 0, pixels.data.get());
}

void freeTexture(int& texture)
{
    if (texture)
        nvgDeleteImage(brls::Application::getNVGContext(), texture);
    texture = 0;
}

// Copia leve (so o que o estado e o resumo usam) para recalcular fora da thread da tela.
std::vector<store::Package> statusCopy(const std::vector<store::Package>& all)
{
    std::vector<store::Package> light(all.size());
    for (size_t i = 0; i < all.size(); i++)
    {
        light[i].name    = all[i].name;
        light[i].version = all[i].version;
        light[i].binary  = all[i].binary;
    }
    return light;
}

void copyStatus(std::vector<store::Package>& all, const std::vector<store::Package>& light)
{
    for (size_t i = 0; i < all.size() && i < light.size(); i++)
    {
        all[i].status           = light[i].status;
        all[i].installedVersion = light[i].installedVersion;
    }
}

// ---------------------------------------------------------------- pecas da tela

// Aviso no canto (igual ao das outras telas).
struct Toast
{
    brls::Box* box     = nullptr;
    brls::Label* label = nullptr;
    size_t delay       = 0;

    void attach(brls::Box* root)
    {
        box = new brls::Box(brls::Axis::ROW);
        box->setPositionType(brls::PositionType::ABSOLUTE);
        box->setPositionTop(22);
        box->setPositionRight(64);
        box->setPadding(14, 22, 14, 22);
        box->setCornerRadius(12);
        box->setBackgroundColor(INK);
        label = makeLabel("", TEXT_BOLD, 20, CREAM);
        box->addView(label);
        box->setVisibility(brls::Visibility::GONE);
        root->addView(box);
    }

    void show(const std::string& text)
    {
        if (!box)
            return;
        label->setText(text);
        box->setVisibility(brls::Visibility::VISIBLE);
        brls::cancelDelay(delay);
        auto* target = box;
        delay = brls::delay(3200, [target] { target->setVisibility(brls::Visibility::GONE); });
    }

    void stop() { brls::cancelDelay(delay); }
};

brls::Box* makeHeader(const std::string& eyebrow, const std::string& title, brls::Label** titleOut = nullptr)
{
    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(124);
    top->setPadding(24, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::FLEX_START);
    top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    auto* heading = new brls::Box(brls::Axis::COLUMN);
    heading->addView(makeLabel(spaced(eyebrow), TEXT_BOLD, 16, MUTED));
    auto* h2 = makeLabel(upper(title), DISPLAY_BOLD, 58, INK);
    h2->setMarginTop(4);
    heading->addView(h2);
    if (titleOut)
        *titleOut = h2;
    top->addView(heading);
    return top;
}

brls::Box* makeBand()
{
    auto* band = new brls::Box(brls::Axis::ROW);
    band->setHeight(72);
    band->setPadding(0, 64, 0, 64);
    band->setBackgroundColor(BAND);
    band->setAlignItems(brls::AlignItems::CENTER);
    return band;
}

brls::Label* addHint(brls::Box* band, const std::string& key, const std::string& text, bool first,
    brls::Box** itemOut = nullptr)
{
    auto* label = makeLabel(text, TEXT_BOLD, 19, INK);
    auto* item  = touchHint(key, label, 10);
    item->setMarginLeft(first ? 0 : 26);
    band->addView(item);
    if (itemOut)
        *itemOut = item;
    return label;
}

void addSpacer(brls::Box* box)
{
    auto* spacer = new brls::Box();
    spacer->setGrow(1);
    box->addView(spacer);
}

brls::Label* wrapped(const std::string& text, const std::string& font, float size, NVGcolor color, float width)
{
    auto* label = makeLabel(text, font, size, color);
    label->setSingleLine(false);
    label->setWidth(width);
    label->setShrink(0);
    return label;
}

// Botao de painel: bolinha com a tecla e o texto (como o "Entendi" das novidades).
brls::Box* makeButton(const std::string& key, const std::string& text, NVGcolor bg, NVGcolor fg, brls::Label** labelOut)
{
    auto* button = new brls::Box(brls::Axis::ROW);
    button->setHeight(56);
    button->setPadding(0, 18, 0, 18);
    button->setCornerRadius(12);
    button->setBackgroundColor(bg);
    button->setAlignItems(brls::AlignItems::CENTER);
    button->setFocusable(true);
    button->setHighlightCornerRadius(14);
    button->setHideHighlightBackground(true);
    auto* dot = new brls::Box(brls::Axis::ROW);
    dot->setSize(brls::Size(26, 26));
    dot->setCornerRadius(13);
    dot->setBackgroundColor(fg);
    dot->setAlignItems(brls::AlignItems::CENTER);
    dot->setJustifyContent(brls::JustifyContent::CENTER);
    dot->setMarginRight(12);
    auto* keyLabel = makeLabel(key, TEXT_BOLD, 15, bg);
    keyLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    dot->addView(keyLabel);
    button->addView(dot);
    auto* label = makeLabel(text, TEXT_BOLD, 20, fg);
    button->addView(label);
    if (labelOut)
        *labelOut = label;
    button->addGestureRecognizer(new brls::TapGestureRecognizer(button));
    return button;
}

// Painel modal de confirmacao (lista de pastas opcional). Fecha uma vez so.
void confirmModal(const std::string& eyebrow, const std::string& title, const std::string& text,
    const std::vector<std::string>& places, const std::string& note, const std::string& okText, bool danger,
    std::function<void()> onOk, std::function<void()> onCancel)
{
    const float WIDTH = 640, SIDE = 32, INNER = WIDTH - 2 * SIDE;
    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(WIDTH);
    panel->setPadding(30, SIDE, 26, SIDE);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(CREAM);
    auto* kicker = makeLabel(spaced(eyebrow), TEXT_BOLD, 14, MUTED);
    kicker->setWidth(INNER);
    panel->addView(kicker);
    auto* head = makeLabel(upper(title), DISPLAY_BOLD, 40, INK);
    head->setMarginTop(6);
    head->setWidth(INNER);
    panel->addView(head);
    auto* body = wrapped(text, TEXT, 18, INK, INNER);
    body->setMarginTop(10);
    panel->addView(body);

    if (!places.empty())
    {
        auto* list = new brls::Box(brls::Axis::COLUMN);
        list->setMarginTop(14);
        list->setPadding(12, 16, 12, 16);
        list->setCornerRadius(10);
        list->setBackgroundColor(SURFACE);
        const size_t SHOW = 6;
        for (size_t i = 0; i < places.size() && i < SHOW; i++)
        {
            auto* line = makeLabel(places[i], TEXT_BOLD, 16, INK);
            line->setWidth(INNER - 32);
            if (i)
                line->setMarginTop(4);
            list->addView(line);
        }
        if (places.size() > SHOW)
        {
            auto* more = makeLabel(i18n::format(tr("e mais %d"), (int)(places.size() - SHOW)), TEXT, 15, MUTED);
            more->setMarginTop(4);
            list->addView(more);
        }
        panel->addView(list);
    }
    if (!note.empty())
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setMarginTop(14);
        row->setAlignItems(brls::AlignItems::FLEX_START);
        auto* mark = new brls::Box(brls::Axis::ROW);
        mark->setSize(brls::Size(22, 22));
        mark->setCornerRadius(11);
        mark->setBackgroundColor(INK);
        mark->setAlignItems(brls::AlignItems::CENTER);
        mark->setJustifyContent(brls::JustifyContent::CENTER);
        mark->setMarginRight(10);
        auto* bang = makeLabel("!", TEXT_BOLD, 14, CREAM);
        bang->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        mark->addView(bang);
        row->addView(mark);
        row->addView(wrapped(note, TEXT, 16, MUTED, INNER - 32));
        panel->addView(row);
    }

    auto* buttons = new brls::Box(brls::Axis::ROW);
    buttons->setMarginTop(22);
    auto* ok = makeButton("A", okText, danger ? RED : INK, danger ? nvgRGB(255, 255, 255) : CREAM, nullptr);
    ok->setGrow(1);
    auto* cancel = makeButton("B", tr("Cancelar"), SURFACE, INK, nullptr);
    cancel->setGrow(1);
    cancel->setMarginLeft(12);
    buttons->addView(ok);
    buttons->addView(cancel);
    panel->addView(buttons);
    backdrop->addView(panel);

    auto closing = std::make_shared<bool>(false);
    auto finish  = [closing](std::function<void()> then)
    {
        if (*closing)
            return;
        *closing = true;
        brls::Application::popActivity(brls::TransitionAnimation::NONE, then ? then : [] {});
    };
    ok->registerClickAction([finish, onOk](brls::View*) { finish(onOk); return true; });
    cancel->registerClickAction([finish, onCancel](brls::View*) { finish(onCancel); return true; });
    backdrop->registerAction(tr("Cancelar"), brls::BUTTON_B,
        [finish, onCancel](brls::View*)
        {
            finish(onCancel);
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(ok);
}

// Coluna de texto sem alvo de toque (o foco fica no ScrollingFrame; ver whats_new.cpp).
class TextColumn : public brls::Box
{
  public:
    TextColumn() : brls::Box(brls::Axis::COLUMN) {}
    brls::View* hitTest(brls::Point) override { return nullptr; }
};

// Texto longo (novidades) num painel com rolagem.
void textModal(const std::string& eyebrow, const std::string& title, const std::string& text)
{
    const float WIDTH = 900, SIDE = 34, INNER = WIDTH - 2 * SIDE;
    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(WIDTH);
    panel->setPadding(30, SIDE, 26, SIDE);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    auto* kicker = makeLabel(spaced(eyebrow), TEXT_BOLD, 16, MUTED);
    kicker->setWidth(INNER);
    panel->addView(kicker);
    auto* head = makeLabel(upper(title), DISPLAY_BOLD, 44, INK);
    head->setMarginTop(6);
    head->setWidth(INNER);
    panel->addView(head);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setMarginTop(16);
    scroll->setHeight(400);
    scroll->setWidth(INNER);
    auto* content = new TextColumn();
    content->setWidth(INNER);
    // Uma Label por paragrafo: o borealis pula as que estao fora da tela.
    std::string body = clip(text, 8000);
    size_t start = 0;
    int count    = 0;
    while (start <= body.size() && count < 160)
    {
        size_t end       = body.find('\n', start);
        std::string line = body.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty())
        {
            auto* label = wrapped(line, TEXT, 18, INK, INNER - 8);
            label->setMarginBottom(6);
            content->addView(label);
            count++;
        }
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    scroll->setContentView(content);
    panel->addView(scroll);
    auto* foot = makeLabel(tr("rolar com o direcional  \xC2\xB7  B fecha"), TEXT_BOLD, 16, MUTED);
    foot->setMarginTop(14);
    panel->addView(foot);
    backdrop->addView(panel);

    auto closing = std::make_shared<bool>(false);
    backdrop->registerAction(tr("Voltar"), brls::BUTTON_B,
        [closing](brls::View*)
        {
            if (!*closing)
            {
                *closing = true;
                brls::Application::popActivity();
            }
            return true;
        });
    brls::Application::pushActivity(new OverlayActivity(backdrop));
    brls::Application::giveFocus(scroll);
}
} // namespace

// ---------------------------------------------------------------- imagem da loja

namespace storeui
{
// Imagem com cantos arredondados: cobre a area (cortando) ou cabe inteira (fit).
// Sem textura desenha a cor e as iniciais do app. Nao e dona da textura.
class StoreImage : public brls::View
{
  public:
    StoreImage(float radius, bool fit = false)
        : radius(radius)
        , fit(fit)
    {
    }

    void setTexture(int value)
    {
        texture = value;
        brls::Application::requestFrame();
    }

    void setPlaceholder(NVGcolor value, const std::string& text)
    {
        color = value;
        mono  = text;
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (texture)
        {
            int iw = 0, ih = 0;
            nvgImageSize(vg, texture, &iw, &ih);
            if (iw > 0 && ih > 0)
            {
                float sx = width / iw, sy = height / ih;
                float scale = fit ? std::min(sx, sy) : std::max(sx, sy);
                float dw = iw * scale, dh = ih * scale;
                float dx = x + (width - dw) / 2, dy = y + (height - dh) / 2;
                NVGpaint paint = nvgImagePattern(vg, dx, dy, dw, dh, 0, texture, getAlpha());
                nvgBeginPath(vg);
                if (fit)
                    nvgRoundedRect(vg, dx, dy, dw, dh, radius);
                else
                    nvgRoundedRect(vg, x, y, width, height, radius);
                nvgFillPaint(vg, paint);
                nvgFill(vg);
                return;
            }
        }
        if (fit)
            return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, radius);
        nvgFillColor(vg, a(color));
        nvgFill(vg);
        if (mono.empty())
            return;
        int face = brls::Application::getFont(DISPLAY_BOLD);
        if (face == brls::FONT_INVALID)
            face = brls::Application::getFont(brls::FONT_REGULAR);
        nvgFontFaceId(vg, face);
        nvgFontSize(vg, std::min(56.0f, height * 0.36f));
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 235)));
        nvgText(vg, x + width / 2, y + height / 2 + 2, mono.c_str(), nullptr);
    }

  private:
    int texture = 0;
    float radius;
    bool fit;
    NVGcolor color = nvgRGB(0x40, 0x40, 0x40);
    std::string mono;
};
} // namespace storeui

using storeui::StoreImage;

// ---------------------------------------------------------------- detalhes

namespace
{
class StoreDetailActivity : public brls::Activity
{
  public:
    StoreDetailActivity(std::shared_ptr<storeui::Shared> shared, int index)
        : shared(std::move(shared))
        , index(index)
    {
    }

    ~StoreDetailActivity() override
    {
        *alive = false;
        if (cancel)
            cancel->store(true);
        toast.stop();
        freeTexture(bannerTexture);
        freeTexture(thumbTexture);
    }

    brls::View* createContentView() override;

  private:
    enum class Phase
    {
        Idle,
        Downloading,
        Installing,
        Removing,
    };

    std::shared_ptr<storeui::Shared> shared;
    int index;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::shared_ptr<std::atomic<bool>> cancel;
    Phase phase       = Phase::Idle;
    int percent       = 0;
    int bannerTexture = 0;
    int thumbTexture  = 0;

    StoreImage* banner        = nullptr;
    StoreImage* thumb         = nullptr;
    brls::Box* thumbBox       = nullptr;
    brls::Label* versionValue = nullptr;
    brls::Label* versionNote  = nullptr;
    brls::Box* primaryBox     = nullptr;
    brls::Label* primaryText  = nullptr;
    brls::Box* removeBox      = nullptr;
    brls::Label* hintA        = nullptr;
    brls::Box* hintY          = nullptr;
    Toast toast;

    const store::Package& package() const { return shared->packages[(size_t)index]; }
    void refresh();
    void primary();
    void askRemove();
    void install(store::Plan plan);
    void finishStatus(std::vector<store::Package> light, const std::string& message);
    void loadImages();
    void openPrints(int number);
};

void StoreDetailActivity::refresh()
{
    const store::Package& p = package();
    std::string note;
    if (p.status == store::Status::Update && !p.installedVersion.empty())
        note = i18n::format(tr("voce tem %s"), p.installedVersion.c_str());
    else if (p.status == store::Status::Installed)
        note = tr("instalado");
    versionValue->setText(p.version.empty() ? "-" : p.version);
    versionNote->setText(note);

    std::string text, hint;
    switch (phase)
    {
        case Phase::Downloading:
            text = i18n::format(tr("Baixando %d%%  \xC2\xB7  A cancela"), percent);
            hint = tr("Cancelar");
            break;
        case Phase::Installing:
            text = i18n::format(tr("Instalando %d%%"), percent);
            hint = tr("Aguarde");
            break;
        case Phase::Removing:
            text = tr("Removendo...");
            hint = tr("Aguarde");
            break;
        case Phase::Idle:
            if (p.status == store::Status::Update)
            {
                text = i18n::format(tr("Atualizar para %s"), p.version.c_str());
                hint = tr("Atualizar");
            }
            else if (p.status == store::Status::Installed)
                text = hint = tr("Reinstalar");
            else
                text = hint = tr("Instalar");
            break;
    }
    primaryText->setText(text);
    hintA->setText(hint);
    bool removable = phase == Phase::Idle && p.status != store::Status::Get;
    removeBox->setVisibility(removable ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    hintY->setVisibility(removable ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    if (!removable && brls::Application::getCurrentFocus() == removeBox)
        brls::Application::giveFocus(primaryBox);
}

void StoreDetailActivity::primary()
{
    if (phase == Phase::Downloading)
    {
        if (cancel)
            cancel->store(true);
        return;
    }
    if (phase != Phase::Idle || shared->busy)
        return;
    phase         = Phase::Downloading;
    percent       = 0;
    shared->busy  = true;
    cancel        = std::make_shared<std::atomic<bool>>(false);
    refresh();

    store::Package copy = package();
    auto token  = alive;
    auto sh     = shared;
    auto flag   = cancel;
    auto* self  = this;
    brls::async(
        [copy, token, sh, flag, self]
        {
            auto progress = [token, self](int value)
            {
                brls::sync(
                    [token, self, value]
                    {
                        if (*token && self->phase == Phase::Downloading && value != self->percent)
                        {
                            self->percent = value;
                            self->refresh();
                        }
                    });
            };
            store::Plan plan = store::prepare(copy, progress, flag.get());
            brls::sync(
                [token, sh, self, plan, copy]
                {
                    if (!*token)
                    {
                        store::discard(plan);
                        sh->busy = false;
                        return;
                    }
                    if (!plan.error.empty())
                    {
                        self->phase = Phase::Idle;
                        sh->busy    = false;
                        self->refresh();
                        self->toast.show(plan.error);
                        return;
                    }
                    std::string eyebrow = std::string(tr("Instalar")) + " " + copy.title + " " + copy.version;
                    auto cancelled = [token, sh, self, plan]
                    {
                        store::discard(plan);
                        sh->busy = false;
                        if (!*token)
                            return;
                        self->phase = Phase::Idle;
                        self->refresh();
                    };
                    // Segundo passo: grava fora de /switch? Mostra onde e pede confirmacao.
                    auto askSystem = [token, self, plan, eyebrow, cancelled]
                    {
                        if (!*token)
                        {
                            cancelled();
                            return;
                        }
                        if (!plan.outsideSwitch)
                        {
                            self->install(plan);
                            return;
                        }
                        std::string text = plan.sysmodule
                            ? tr("Alem da pasta do app, ele grava um modulo que roda em segundo plano:")
                            : tr("Alem da pasta do app, ele grava arquivos fora de /switch:");
                        std::string note = plan.sysmodule
                            ? tr("Passa a valer depois de reiniciar o console. Da para desligar em Sistema > Modulos se algo der errado.")
                            : "";
                        confirmModal(eyebrow, tr("Este app mexe no sistema"), text, plan.places, note, tr("Instalar"),
                            false,
                            [token, self, plan, cancelled]
                            {
                                if (*token)
                                    self->install(plan);
                                else
                                    cancelled();
                            },
                            cancelled);
                    };
                    if (plan.existing.empty())
                    {
                        askSystem();
                        return;
                    }
                    // Primeiro passo: o app ja esta no cartao, instalado por fora da loja.
                    confirmModal(eyebrow, tr("Este app ja esta no cartao"),
                        tr("Ele foi instalado por fora da loja. Os arquivos que o pacote traz vao ser substituidos em:"),
                        plan.existing,
                        tr("Configuracoes e jogos que o pacote nao traz continuam como estao. Se depois remover pela loja, os arquivos que ela instalou saem junto."),
                        tr("Substituir"), false,
                        // O confirmModal chama isto de dentro do popActivity: abre o proximo painel no quadro seguinte.
                        [askSystem] { brls::sync(askSystem); },
                        cancelled);
                });
        });
}

void StoreDetailActivity::install(store::Plan plan)
{
    phase   = Phase::Installing;
    percent = 0;
    refresh();
    store::Package copy = package();
    bool wasInstalled   = copy.status != store::Status::Get;
    auto light          = statusCopy(shared->packages);
    auto token          = alive;
    auto sh             = shared;
    auto* self          = this;
    brls::async(
        [copy, plan, light, token, sh, self, wasInstalled]() mutable
        {
            auto progress = [token, self](int value)
            {
                brls::sync(
                    [token, self, value]
                    {
                        if (*token && self->phase == Phase::Installing && value != self->percent)
                        {
                            self->percent = value;
                            self->refresh();
                        }
                    });
            };
            std::string error = store::apply(copy, plan, progress);
            store::refreshStatus(light);
            store::writeSummary(light);
            std::string message;
            if (!error.empty())
                message = error;
            else if (plan.sysmodule)
                message = tr("Instalado: reinicie o console para ativar");
            else
                message = i18n::format(wasInstalled ? tr("%s atualizado") : tr("%s instalado"), copy.title.c_str());
            sysapp::log("loja: %s %s", copy.name.c_str(), error.empty() ? "instalado" : error.c_str());
            brls::sync(
                [token, sh, self, light, message]
                {
                    copyStatus(sh->packages, light);
                    sh->changed = true;
                    sh->busy    = false;
                    if (!*token)
                        return;
                    self->phase = Phase::Idle;
                    self->refresh();
                    self->toast.show(message);
                });
        });
}

void StoreDetailActivity::askRemove()
{
    const store::Package& p = package();
    if (phase != Phase::Idle || shared->busy || p.status == store::Status::Get)
        return;
    auto token = alive;
    auto* self = this;
    confirmModal(std::string(tr("Remover")) + " " + p.title, tr("Remover este app?"),
        tr("Apaga os arquivos que a loja instalou. Configuracoes e saves do app ficam no cartao."), {}, "",
        tr("Remover"), true,
        [token, self]
        {
            if (!*token || self->shared->busy)
                return;
            self->phase        = Phase::Removing;
            self->shared->busy = true;
            self->refresh();
            std::string name  = self->package().name;
            std::string title = self->package().title;
            auto light        = statusCopy(self->shared->packages);
            auto sh           = self->shared;
            brls::async(
                [name, title, light, token, sh, self]() mutable
                {
                    std::string error = store::remove(name);
                    store::refreshStatus(light);
                    store::writeSummary(light);
                    std::string message = error.empty() ? i18n::format(tr("%s removido"), title.c_str()) : error;
                    brls::sync(
                        [token, sh, self, light, message]
                        {
                            copyStatus(sh->packages, light);
                            sh->changed = true;
                            sh->busy    = false;
                            if (!*token)
                                return;
                            self->phase = Phase::Idle;
                            self->refresh();
                            self->toast.show(message);
                        });
                });
        },
        nullptr);
}

void StoreDetailActivity::loadImages()
{
    const store::Package& p = package();
    std::string name = p.name;
    int screens      = p.screens;
    auto token       = alive;
    auto* self       = this;
    brls::async(
        [name, screens, token, self]
        {
            std::string bytes;
            Pixels banner;
            if (store::fetchImage(store::bannerUrl(name), bytes).empty())
                banner = decodeMemory(bytes, 760);
            bytes.clear();
            bytes.shrink_to_fit();
            brls::sync(
                [token, self, banner]
                {
                    if (!*token || !banner.data)
                        return;
                    self->bannerTexture = makeTexture(banner);
                    self->banner->setTexture(self->bannerTexture);
                });
            if (screens <= 0 || !*token)
                return;
            Pixels thumb;
            if (store::fetchImage(store::screenUrl(name, 1), bytes).empty())
                thumb = decodeMemory(bytes, 320);
            brls::sync(
                [token, self, thumb]
                {
                    if (!*token || !thumb.data)
                        return;
                    self->thumbTexture = makeTexture(thumb);
                    self->thumb->setTexture(self->thumbTexture);
                });
        });
}

// Print em tela cheia; L/R ou o direcional trocam (um por vez na memoria).
void StoreDetailActivity::openPrints(int number)
{
    const store::Package& p = package();
    if (p.screens <= 0)
        return;
    struct Viewer
    {
        std::string name;
        int count   = 0;
        int current = 1;
        int texture = 0;
        int loading = 0; // pedido mais recente (descarta respostas antigas)
        StoreImage* image   = nullptr;
        brls::Label* label  = nullptr;
        std::shared_ptr<bool> alive = std::make_shared<bool>(true);
        ~Viewer() { freeTexture(texture); }
    };
    auto viewer     = std::make_shared<Viewer>();
    viewer->name    = p.name;
    viewer->count   = p.screens;
    viewer->current = std::clamp(number, 1, p.screens);

    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 225));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);
    auto* image = new StoreImage(10, true);
    image->setDimensions(1120, 630);
    backdrop->addView(image);
    auto* label = makeLabel("", TEXT_BOLD, 18, nvgRGB(0xf4, 0xf0, 0xe6));
    label->setMarginTop(14);
    backdrop->addView(label);
    viewer->image = image;
    viewer->label = label;

    std::weak_ptr<Viewer> weak = viewer;
    auto show = [weak](int next)
    {
        auto v = weak.lock();
        if (!v)
            return;
        v->current = next;
        int request = ++v->loading;
        v->label->setText(i18n::format(tr("Print %d de %d  \xC2\xB7  L R troca  \xC2\xB7  B fecha"), v->current, v->count)
                          + "  \xC2\xB7  " + tr("carregando..."));
        std::string url = store::screenUrl(v->name, next);
        auto token      = v->alive;
        brls::async(
            [url, weak, token, request]
            {
                std::string bytes;
                Pixels pixels;
                std::string error = store::fetchImage(url, bytes);
                if (error.empty())
                    pixels = decodeMemory(bytes, 1280);
                brls::sync(
                    [weak, token, request, pixels, error]
                    {
                        auto v = weak.lock();
                        if (!v || !*token || request != v->loading)
                            return;
                        freeTexture(v->texture);
                        v->texture = makeTexture(pixels);
                        v->image->setTexture(v->texture);
                        std::string text = i18n::format(tr("Print %d de %d  \xC2\xB7  L R troca  \xC2\xB7  B fecha"),
                            v->current, v->count);
                        if (!v->texture)
                            text += "  \xC2\xB7  " + (error.empty() ? std::string(tr("imagem indisponivel")) : error);
                        v->label->setText(text);
                    });
            });
    };
    auto step = [weak, show](int delta)
    {
        auto v = weak.lock();
        if (!v || v->count <= 1)
            return;
        int next = (v->current - 1 + delta + v->count) % v->count + 1;
        // Libera a anterior antes de baixar a proxima (uma por vez no heap).
        v->image->setTexture(0);
        freeTexture(v->texture);
        show(next);
    };
    auto closing = std::make_shared<bool>(false);
    // O Viewer vive enquanto a tela existe: as acoes guardam o shared_ptr.
    backdrop->registerAction(tr("Voltar"), brls::BUTTON_B,
        [viewer, closing](brls::View*)
        {
            if (!*closing)
            {
                *closing       = true;
                *viewer->alive = false;
                viewer->image->setTexture(0);
                brls::Application::popActivity(brls::TransitionAnimation::FADE,
                    [viewer] { freeTexture(viewer->texture); });
            }
            return true;
        });
    for (auto button : { brls::BUTTON_LB, brls::BUTTON_NAV_LEFT })
        backdrop->registerAction("", button, [step](brls::View*) { step(-1); return true; }, true);
    for (auto button : { brls::BUTTON_RB, brls::BUTTON_NAV_RIGHT })
        backdrop->registerAction("", button, [step](brls::View*) { step(1); return true; }, true);
    backdrop->addGestureRecognizer(new brls::TapGestureRecognizer(
        [step](brls::TapGestureStatus status, brls::Sound*)
        {
            if (status.state == brls::GestureState::END)
                brls::sync([step, x = status.position.x] { step(x < 640 ? -1 : 1); });
        }));
    brls::Application::pushActivity(new OverlayActivity(backdrop));
    show(viewer->current);
}

brls::View* StoreDetailActivity::createContentView()
{
    const store::Package& p = package();
    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    std::string category = p.category.empty() ? "" : p.category;
    for (int i = 1; i < CATEGORY_UPDATES; i++)
        if (p.category == CATEGORY_KEYS[i])
            category = tr(CATEGORY_NAMES[i]);
    std::string eyebrow = std::string(tr("Loja")) + (category.empty() ? "" : " \xC2\xB7 " + category);
    brls::Label* title  = nullptr;
    root->addView(makeHeader(eyebrow, p.title.empty() ? p.name : p.title, &title));
    title->setWidth(1152);

    auto* body = new brls::Box(brls::Axis::ROW);
    body->setGrow(1);
    body->setPadding(0, 64, 16, 64);

    // Esquerda: banner, sobre e prints.
    const float LEFT = 760;
    auto* left = new brls::Box(brls::Axis::COLUMN);
    left->setWidth(LEFT);
    banner = new StoreImage(14);
    banner->setDimensions(LEFT, 188);
    banner->setPlaceholder(colorOf(p.name), initials(p.title.empty() ? p.name : p.title));
    left->addView(banner);
    auto* aboutHead = makeLabel(spaced(tr("Sobre")), TEXT_BOLD, 14, MUTED);
    aboutHead->setMarginTop(16);
    left->addView(aboutHead);
    std::string about = !p.details.empty() ? p.details : p.description;
    for (char& c : about)
        if (c == '\n' || c == '\t')
            c = ' ';
    if (about.empty())
        about = tr("Sem descricao na loja.");
    auto* aboutText = wrapped(clip(about, p.screens > 0 ? 330 : 480), TEXT, 18, INK, LEFT);
    aboutText->setMarginTop(6);
    left->addView(aboutText);

    if (p.screens > 0)
    {
        auto* prints = new brls::Box(brls::Axis::ROW);
        prints->setMarginTop(14);
        prints->setAlignItems(brls::AlignItems::CENTER);
        thumbBox = new brls::Box(brls::Axis::ROW);
        thumbBox->setDimensions(160, 90);
        thumbBox->setCornerRadius(8);
        thumbBox->setFocusable(true);
        thumbBox->setHighlightCornerRadius(10);
        thumbBox->setHideHighlightBackground(true);
        thumb = new StoreImage(8);
        thumb->setDimensions(160, 90);
        thumb->setPlaceholder(SURFACE, "");
        thumbBox->addView(thumb);
        thumbBox->registerClickAction([this](brls::View*) { openPrints(1); return true; });
        thumbBox->addGestureRecognizer(new brls::TapGestureRecognizer(thumbBox));
        prints->addView(thumbBox);
        std::string count = p.screens == 1 ? std::string(tr("1 print")) : i18n::format(tr("%d prints"), p.screens);
        auto* note = makeLabel(count + "  \xC2\xB7  " + tr("A em Prints amplia"), TEXT_BOLD, 16, MUTED);
        note->setMarginLeft(16);
        prints->addView(note);
        left->addView(prints);
    }
    body->addView(left);

    // Direita: ficha e botoes.
    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setGrow(1);
    panel->setWidth(1);
    panel->setMarginLeft(20);
    panel->setPadding(16, 20, 16, 20);
    panel->setCornerRadius(16);
    panel->setBackgroundColor(SURFACE);
    const float INNER = 1152 - LEFT - 20 - 40;
    auto row = [panel, INNER](const std::string& key, const std::string& value, const std::string& note,
                   brls::Label** valueOut, brls::Label** noteOut, bool first)
    {
        auto* keyLabel = makeLabel(spaced(key), TEXT_BOLD, 12, MUTED);
        keyLabel->setMarginTop(first ? 0 : 10);
        panel->addView(keyLabel);
        auto* line = new brls::Box(brls::Axis::ROW);
        line->setAlignItems(brls::AlignItems::FLEX_END);
        line->setMarginTop(2);
        auto* valueLabel = makeLabel(value, TEXT_BOLD, 19, INK);
        valueLabel->setWidth(note.empty() && !noteOut ? INNER : INNER * 0.45f);
        line->addView(valueLabel);
        auto* noteLabel = makeLabel(note, TEXT, 15, MUTED);
        noteLabel->setWidth(INNER * 0.55f);
        noteLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
        noteLabel->setMarginBottom(2);
        if (!note.empty() || noteOut)
            line->addView(noteLabel);
        panel->addView(line);
        if (valueOut)
            *valueOut = valueLabel;
        if (noteOut)
            *noteOut = noteLabel;
    };
    row(tr("Versao"), p.version, "", &versionValue, &versionNote, true);
    row(tr("Autor"), p.author.empty() ? "-" : p.author, "", nullptr, nullptr, false);
    std::string size = p.sizeKb ? formatSize((uint64_t)p.sizeKb * 1024) : "-";
    std::string disk = p.extractedKb ? i18n::format(tr("%s no SD"), formatSize((uint64_t)p.extractedKb * 1024).c_str()) : "";
    row(tr("Tamanho"), size, disk, nullptr, nullptr, false);
    row(tr("Licenca"), p.license.empty() ? "-" : p.license, "", nullptr, nullptr, false);
    row((i18n::english() ? "Updated" : "Atualizado"), formatDay(p.updatedKey), "", nullptr, nullptr, false);
    row(tr("Downloads"), formatCount(p.downloads), "", nullptr, nullptr, false);

    addSpacer(panel);
    primaryBox = makeButton("A", "", INK, CREAM, &primaryText);
    primaryText->setWidth(INNER - 80);
    primaryBox->registerClickAction([this](brls::View*) { primary(); return true; });
    panel->addView(primaryBox);
    brls::Label* removeText = nullptr;
    removeBox = makeButton("Y", tr("Remover"), CREAM, INK, &removeText);
    removeBox->setMarginTop(10);
    removeBox->registerClickAction([this](brls::View*) { askRemove(); return true; });
    panel->addView(removeBox);
    if (p.binary.rfind("/switch/", 0) == 0)
    {
        // Diz onde o app fica, nao tudo que o pacote grava (isso aparece na confirmacao).
        // Um .nro solto em /switch aparece com o nome do arquivo.
        std::string folder = p.binary.substr(0, p.binary.rfind('/'));
        if (folder == "/switch")
            folder = p.binary;
        auto* where = makeLabel(i18n::format(tr("O app fica em %s"), folder.c_str()), TEXT, 15, MUTED);
        where->setWidth(INNER);
        where->setMarginTop(10);
        panel->addView(where);
    }
    body->addView(panel);
    // Foco inicial no botao de acao (a dica A fala dele), nao na miniatura do print.
    body->setDefaultFocusedIndex(1);
    root->addView(body);

    auto* band = makeBand();
    hintA = addHint(band, "A", tr("Instalar"), true);
    addHint(band, "Y", tr("Remover"), false, &hintY);
    addHint(band, "X", tr("Novidades"), false);
    addHint(band, "B", tr("Voltar"), false);
    addSpacer(band);
    band->addView(makeLabel(tr("Dados da Homebrew App Store"), TEXT, 16, MUTED));
    root->addView(band);
    toast.attach(root);

    root->registerAction(tr("Remover"), brls::BUTTON_Y,
        [this](brls::View*)
        {
            askRemove();
            return true;
        });
    root->registerAction(tr("Novidades"), brls::BUTTON_X,
        [this](brls::View*)
        {
            const store::Package& pkg = package();
            if (pkg.changelog.empty())
                toast.show(tr("Sem novidades registradas na loja"));
            else
                textModal(std::string(tr("Novidades")) + " \xC2\xB7 " + pkg.version, pkg.title, pkg.changelog);
            return true;
        });
    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [this](brls::View*)
        {
            if (phase == Phase::Downloading)
            {
                if (cancel)
                    cancel->store(true);
                return true;
            }
            if (phase != Phase::Idle) // instalando: nao sai no meio
                return true;
            brls::Application::popActivity();
            return true;
        });

    refresh();
    loadImages();
    return root;
}
} // namespace

// ---------------------------------------------------------------- lista

StoreActivity::StoreActivity(std::string openPackage, std::function<void()> onChanged)
    : openPackage(std::move(openPackage))
    , onChanged(std::move(onChanged))
{
}

StoreActivity::~StoreActivity()
{
    *alive = false;
    shared->cancel = true;
    brls::cancelDelay(toastDelay);
    for (auto& entry : icons)
        freeTexture(entry.second.texture);
    icons.clear();
    if (shared->changed && onChanged)
    {
        auto callback = onChanged;
        brls::sync([callback] { callback(); });
    }
}

std::string StoreActivity::updatedText() const
{
    if (!shared->fetched)
        return tr("Homebrew App Store");
    long age = (long)(std::time(nullptr) - shared->fetched);
    std::string when;
    if (age < 3600)
        when = tr("atualizado agora");
    else if (age < 48 * 3600)
        when = i18n::format(tr("atualizado ha %d h"), (int)(age / 3600));
    else
        when = i18n::format(tr("atualizado ha %d dias"), (int)(age / 86400));
    return std::string(tr("Homebrew App Store")) + "  \xC2\xB7  " + when;
}

void StoreActivity::toast(const std::string& text)
{
    toastLabel->setText(text);
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(3200, [box] { box->setVisibility(brls::Visibility::GONE); });
}

void StoreActivity::refreshChips()
{
    int updates = 0;
    for (const auto& p : shared->packages)
        if (p.status == store::Status::Update)
            updates++;
    for (int i = 0; i < CATEGORY_COUNT; i++)
    {
        bool active = i == category;
        chips[i]->setBackgroundColor(active ? INK : SURFACE);
        chipText[i]->setTextColor(active ? CREAM : MUTED);
        std::string text = spaced(tr(CATEGORY_NAMES[i]));
        if (i == CATEGORY_UPDATES && updates > 0)
            text += "   " + std::to_string(updates);
        chipText[i]->setText(text);
    }
}

void StoreActivity::applyFilter(bool keepPosition)
{
    visible.clear();
    std::string needle = lower(query);
    const auto& all    = shared->packages;
    for (size_t i = 0; i < all.size(); i++)
    {
        const store::Package& p = all[i];
        if (category == CATEGORY_UPDATES)
        {
            if (p.status != store::Status::Update)
                continue;
        }
        else if (category > 0 && p.category != CATEGORY_KEYS[category])
            continue;
        if (!needle.empty() && lower(p.title).find(needle) == std::string::npos
            && lower(p.name).find(needle) == std::string::npos && lower(p.author).find(needle) == std::string::npos
            && lower(p.description).find(needle) == std::string::npos)
            continue;
        visible.push_back((int)i);
    }
    auto byTitle = [&all](int a, int b) { return lower(all[a].title) < lower(all[b].title); };
    if (sort == 0)
        std::stable_sort(visible.begin(), visible.end(),
            [&all](int a, int b) { return all[a].downloads > all[b].downloads; });
    else if (sort == 1)
        std::stable_sort(visible.begin(), visible.end(),
            [&all](int a, int b) { return all[a].updatedKey > all[b].updatedKey; });
    else
        std::stable_sort(visible.begin(), visible.end(), byTitle);

    int rows   = ((int)visible.size() + COLS - 1) / COLS;
    int maxTop = std::max(0, rows - ROWS);
    topRow     = keepPosition ? std::clamp(topRow, 0, maxTop) : 0;

    std::string line;
    if (!query.empty())
        line = i18n::format(tr(visible.size() == 1 ? "%d resultado para \"%s\"" : "%d resultados para \"%s\""),
            (int)visible.size(), query.c_str());
    else
        line = i18n::format(tr(visible.size() == 1 ? "%d app" : "%d apps"), (int)visible.size());
    subtitle->setText(line + "  \xC2\xB7  " + tr(SORT_NAMES[sort]));
    searchText->setText(query.empty() ? std::string(tr("Buscar na loja")) : query);
    searchText->setTextColor(query.empty() ? MUTED : INK);
    refreshChips();
    fill();
    if (!keepPosition)
        focusCard(0);
}

void StoreActivity::fill()
{
    const auto& all = shared->packages;
    for (int slot = 0; slot < CARDS; slot++)
    {
        Card& card = cards[slot];
        size_t at  = (size_t)(topRow * COLS + slot);
        card.package = at < visible.size() ? visible[at] : -1;
        if (card.package < 0)
        {
            card.box->setVisibility(brls::Visibility::INVISIBLE);
            continue;
        }
        const store::Package& p = all[(size_t)card.package];
        card.box->setVisibility(brls::Visibility::VISIBLE);
        std::string title = p.title.empty() ? p.name : p.title;
        card.name->setText(title);
        card.author->setText(p.author);
        card.icon->setPlaceholder(colorOf(p.name), initials(title));
        card.icon->setTexture(iconFor(p.name));
        bool update    = p.status == store::Status::Update;
        bool installed = p.status == store::Status::Installed;
        if (update || installed)
        {
            card.version->setVisibility(brls::Visibility::GONE);
            card.pill->setVisibility(brls::Visibility::VISIBLE);
            card.pill->setBackgroundColor(update ? INK : nvgRGBA(0, 0, 0, 0));
            card.pill->setBorderThickness(update ? 0 : 1.5f);
            card.pill->setBorderColor(MUTED);
            card.pillText->setTextColor(update ? CREAM : MUTED);
            card.pillText->setText(spaced(update ? tr("Atualizar") : tr("Instalado")));
            card.name->setWidth(140);
        }
        else
        {
            card.pill->setVisibility(brls::Visibility::GONE);
            card.version->setVisibility(brls::Visibility::VISIBLE);
            // Versao curta no cartao (ex.: "1.17.x (Sept 9, 2024)" invadia o nome).
            std::string shortVersion = p.version.substr(0, p.version.find_first_of(" ("));
            if (shortVersion.empty())
                shortVersion = p.version;
            if (shortVersion.size() > 9)
                shortVersion = shortVersion.substr(0, 7) + "...";
            card.version->setText(shortVersion);
            card.name->setWidth(160);
        }
    }

    if (!loaded)
        message->setVisibility(brls::Visibility::VISIBLE);
    else if (visible.empty())
    {
        message->setText(category == CATEGORY_UPDATES && query.empty() ? tr("Tudo em dia: nenhuma atualizacao")
                                                                       : tr("Nada encontrado"));
        message->setVisibility(brls::Visibility::VISIBLE);
    }
    else
        message->setVisibility(brls::Visibility::GONE);

    // Foco num cartao que ficou vazio (fim da lista): vai para o ultimo que tem app.
    brls::View* focus = brls::Application::getCurrentFocus();
    for (int slot = 0; slot < CARDS; slot++)
        if (focus == cards[slot].box && cards[slot].package < 0)
        {
            focusCard(slot);
            break;
        }
    requestIcons();
}

void StoreActivity::focusCard(int slot)
{
    for (int s = std::min(slot, CARDS - 1); s >= 0; s--)
        if (cards[s].package >= 0)
        {
            brls::Application::giveFocus(cards[s].box);
            return;
        }
}

// Desce/sobe uma fileira mantendo o foco na mesma coluna (a grade tem 8 cartoes fixos).
bool StoreActivity::moveRows(int delta, int slot)
{
    int rows   = ((int)visible.size() + COLS - 1) / COLS;
    int maxTop = std::max(0, rows - ROWS);
    int next   = std::clamp(topRow + delta, 0, maxTop);
    if (next == topRow)
        return false;
    topRow = next;
    fill();
    if (cards[slot].package >= 0)
        brls::Application::giveFocus(cards[slot].box);
    else
        focusCard(slot);
    return true;
}

void StoreActivity::setCategory(int next)
{
    if (!loaded)
        return;
    category = (next + CATEGORY_COUNT) % CATEGORY_COUNT;
    applyFilter(false);
}

void StoreActivity::cycleSort()
{
    if (!loaded)
        return;
    sort = (sort + 1) % 3;
    applyFilter(false);
    toast(std::string(tr("Ordem: ")) + tr(SORT_NAMES[sort]));
}

void StoreActivity::search()
{
    if (!loaded)
        return;
    std::string text;
    if (!askText(tr("Buscar na loja"), query, 40, text))
        return;
    // Sem espacos nas pontas.
    size_t start = text.find_first_not_of(' ');
    size_t end   = text.find_last_not_of(' ');
    query        = start == std::string::npos ? "" : text.substr(start, end - start + 1);
    applyFilter(false);
}

void StoreActivity::openDetails(int package)
{
    if (package < 0 || package >= (int)shared->packages.size())
        return;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        shared->paused = true; // banner e instalacao usam a rede sem esperar os icones
    }
    lastOpened = package;
    brls::Application::pushActivity(new StoreDetailActivity(shared, package));
}

void StoreActivity::onResume()
{
    if (!loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        shared->paused = false;
    }
    // Voltou dos detalhes: o estado pode ter mudado (instalou/removeu).
    applyFilter(true);

    // Os cartoes sao fixos e a lista pode ter se reordenado: o foco salvo pelo
    // borealis aponta para o cartao (a posicao), nao para o app. Volta para o app aberto.
    int opened = lastOpened;
    lastOpened = -1;
    if (opened < 0 || visible.empty())
        return;
    auto it  = std::find(visible.begin(), visible.end(), opened);
    int slot = -1;
    if (it != visible.end())
    {
        int index  = (int)(it - visible.begin());
        int rows   = ((int)visible.size() + COLS - 1) / COLS;
        int maxTop = std::max(0, rows - ROWS);
        int row    = index / COLS;
        if (row < topRow)
            topRow = row;
        else if (row >= topRow + ROWS)
            topRow = row - ROWS + 1;
        topRow = std::clamp(topRow, 0, maxTop);
        fill();
        slot = index - topRow * COLS;
    }
    // O popActivity restaura o foco depois do onResume: aplica no quadro seguinte.
    auto token = alive;
    brls::sync(
        [token, this, slot]
        {
            if (!*token)
                return;
            if (slot >= 0 && slot < CARDS && cards[slot].package >= 0)
                brls::Application::giveFocus(cards[slot].box);
            else
            {
                // O app saiu da lista (ex.: atualizou e deixou a aba Atualizar): fica num cartao valido.
                brls::View* focus = brls::Application::getCurrentFocus();
                for (int s = 0; s < CARDS; s++)
                    if (focus == cards[s].box)
                        return focusCard(s);
                focusCard(0);
            }
        });
}

int StoreActivity::iconFor(const std::string& name)
{
    auto it = icons.find(name);
    if (it == icons.end())
        return 0;
    it->second.used = ++iconClock;
    return it->second.texture;
}

void StoreActivity::requestIcons()
{
    if (!loaded)
        return;
    // Os 8 da tela e a proxima fileira.
    std::vector<std::string> wanted;
    for (int i = 0; i < CARDS + COLS; i++)
    {
        size_t at = (size_t)(topRow * COLS + i);
        if (at >= visible.size())
            break;
        const std::string& name = shared->packages[(size_t)visible[at]].name;
        if (icons.count(name) || iconFailed.count(name) || iconRequested.count(name))
            continue;
        wanted.push_back(name);
    }
    if (wanted.empty())
        return;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        // A fila velha (fileiras que ja passaram) sai: o que esta na tela vem primeiro.
        for (const auto& old : shared->queue)
            iconRequested.erase(old);
        shared->queue.clear();
        for (const auto& name : wanted)
        {
            shared->queue.push_back(name);
            iconRequested.insert(name);
        }
    }
    pumpIcons();
}

void StoreActivity::pumpIcons()
{
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        if (shared->working || shared->paused || shared->queue.empty())
            return;
        shared->working = true;
    }
    auto sh    = shared;
    auto token = alive;
    auto* self = this;
    brls::async(
        [sh, token, self]
        {
            store::fetchIcons(
                [sh](std::string& name)
                {
                    std::lock_guard<std::mutex> guard(sh->lock);
                    if (sh->paused || sh->queue.empty() || sh->cancel)
                    {
                        sh->working = false;
                        return false;
                    }
                    name = sh->queue.front();
                    sh->queue.pop_front();
                    return true;
                },
                &sh->cancel,
                [token, self](const std::string& name, bool ok)
                {
                    Pixels pixels;
                    if (ok)
                    {
                        pixels = decodeFile(store::iconCachePath(name), 256);
                        if (!pixels.data) // arquivo estragado: baixa de novo na proxima vez
                            ::remove(store::iconCachePath(name).c_str());
                    }
                    brls::sync(
                        [token, self, name, pixels]
                        {
                            if (*token)
                                self->iconLoaded(name, makeTexture(pixels));
                        });
                });
            {
                std::lock_guard<std::mutex> guard(sh->lock);
                sh->working = false;
            }
            // Pode ter chegado pedido novo entre o fim da fila e aqui.
            brls::sync(
                [token, self]
                {
                    if (*token)
                        self->pumpIcons();
                });
        });
}

void StoreActivity::iconLoaded(const std::string& name, int texture)
{
    iconRequested.erase(name);
    if (!texture)
    {
        iconFailed.insert(name);
        return;
    }
    auto it = icons.find(name);
    if (it != icons.end()) // ja tinha (pedido repetido): fica a primeira
    {
        freeTexture(texture);
        return;
    }
    icons[name] = { texture, ++iconClock };
    for (auto& card : cards)
        if (card.package >= 0 && shared->packages[(size_t)card.package].name == name)
            card.icon->setTexture(texture);
    trimIcons();
}

void StoreActivity::trimIcons()
{
    while ((int)icons.size() > ICON_CACHE)
    {
        std::set<std::string> shown;
        for (auto& card : cards)
            if (card.package >= 0)
                shown.insert(shared->packages[(size_t)card.package].name);
        auto oldest = icons.end();
        for (auto it = icons.begin(); it != icons.end(); ++it)
            if (!shown.count(it->first) && (oldest == icons.end() || it->second.used < oldest->second.used))
                oldest = it;
        if (oldest == icons.end())
            return;
        freeTexture(oldest->second.texture);
        icons.erase(oldest);
    }
}

void StoreActivity::load(bool force)
{
    loaded = false;
    failed = false;
    message->setText(tr("Abrindo a loja..."));
    message->setVisibility(brls::Visibility::VISIBLE);
    auto token = alive;
    auto* self = this;
    brls::async(
        [token, self, force]
        {
            auto catalog = std::make_shared<store::Catalog>(store::loadCatalog(force));
            brls::sync(
                [token, self, catalog]
                {
                    if (!*token)
                        return;
                    if (!catalog->error.empty())
                    {
                        self->failed = true;
                        self->message->setText(std::string(tr("Nao foi possivel abrir a loja: ")) + catalog->error
                                               + "  \xC2\xB7  " + tr("A tenta de novo"));
                        return;
                    }
                    self->shared->packages = std::move(catalog->packages);
                    self->shared->fetched  = catalog->fetched;
                    self->loaded           = true;
                    self->updatedNote->setText(self->updatedText());
                    self->applyFilter(false);
                    if (!catalog->warning.empty())
                        self->toast(catalog->warning);
                    if (!self->openPackage.empty())
                    {
                        const auto& all = self->shared->packages;
                        for (size_t i = 0; i < all.size(); i++)
                            if (all[i].name == self->openPackage)
                            {
                                self->openDetails((int)i);
                                break;
                            }
                        self->openPackage.clear();
                    }
                });
        });
}

brls::View* StoreActivity::createContentView()
{
    root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    // Cabecalho com as categorias (L/R).
    auto* top = makeHeader(tr("Homebrews"), tr("Loja"));
    auto* chipRow = new brls::Box(brls::Axis::ROW);
    chipRow->setMarginTop(42);
    chipRow->setAlignItems(brls::AlignItems::CENTER);
    auto* lIcon = new ButtonIcon("L");
    chipRow->addView(lIcon);
    for (int i = 0; i < CATEGORY_COUNT; i++)
    {
        auto* chip = new brls::Box(brls::Axis::ROW);
        chip->setMarginLeft(10);
        // Raio = metade da altura: raio maior que isso vira elipse no nanovg.
        chip->setHeight(30);
        chip->setPadding(0, 16, 0, 16);
        chip->setAlignItems(brls::AlignItems::CENTER);
        chip->setCornerRadius(15);
        auto* text = makeLabel(spaced(tr(CATEGORY_NAMES[i])), TEXT_BOLD, 14, MUTED);
        chip->addView(text);
        chip->addGestureRecognizer(new brls::TapGestureRecognizer(
            [this, i](brls::TapGestureStatus status, brls::Sound*)
            {
                if (status.state == brls::GestureState::END)
                    brls::sync([this, i] { setCategory(i); });
            }));
        chips.push_back(chip);
        chipText.push_back(text);
        chipRow->addView(chip);
    }
    auto* rIcon = new ButtonIcon("R");
    rIcon->setMarginLeft(10);
    chipRow->addView(rIcon);
    top->addView(chipRow);
    root->addView(top);

    // Linha de contagem/ordem e busca.
    auto* info = new brls::Box(brls::Axis::ROW);
    info->setHeight(38);
    info->setMarginTop(6);
    info->setPadding(0, 64, 0, 64);
    info->setAlignItems(brls::AlignItems::CENTER);
    subtitle = makeLabel("", TEXT_BOLD, 17, MUTED);
    subtitle->setWidth(760);
    info->addView(subtitle);
    addSpacer(info);
    auto* searchBox = new brls::Box(brls::Axis::ROW);
    searchBox->setWidth(330);
    searchBox->setHeight(38);
    searchBox->setPadding(0, 6, 0, 18);
    searchBox->setCornerRadius(19);
    searchBox->setBackgroundColor(SURFACE);
    searchBox->setAlignItems(brls::AlignItems::CENTER);
    searchText = makeLabel(tr("Buscar na loja"), TEXT_BOLD, 16, MUTED);
    searchText->setWidth(266);
    searchBox->addView(searchText);
    addSpacer(searchBox);
    searchBox->addView(new ButtonIcon("Y"));
    searchBox->addGestureRecognizer(hintTap(brls::BUTTON_Y));
    info->addView(searchBox);
    root->addView(info);

    // Grade 4x2.
    grid = new brls::Box(brls::Axis::COLUMN);
    grid->setGrow(1);
    grid->setPadding(12, 64, 0, 64);
    for (int r = 0; r < ROWS; r++)
    {
        auto* line = new brls::Box(brls::Axis::ROW);
        line->setMarginTop(r ? 8 : 0);
        for (int c = 0; c < COLS; c++)
        {
            int slot   = r * COLS + c;
            Card& card = cards[slot];
            card.box   = new brls::Box(brls::Axis::COLUMN);
            card.box->setGrow(1);
            card.box->setWidth(1);
            card.box->setHeight(226);
            if (c)
                card.box->setMarginLeft(14);
            card.box->setPadding(11, 11, 10, 11);
            card.box->setCornerRadius(14);
            card.box->setBackgroundColor(SURFACE);
            card.box->setFocusable(true);
            card.box->setHighlightCornerRadius(16);
            card.box->setHideHighlightBackground(true);

            card.icon = new StoreImage(8);
            card.icon->setHeight(150);
            card.box->addView(card.icon);

            auto* nameRow = new brls::Box(brls::Axis::ROW);
            nameRow->setMarginTop(8);
            nameRow->setAlignItems(brls::AlignItems::CENTER);
            nameRow->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
            card.name = makeLabel("", TEXT_BOLD, 18, INK);
            card.name->setWidth(160);
            nameRow->addView(card.name);
            card.version = makeLabel("", TEXT, 15, MUTED);
            card.version->setWidth(90);
            card.version->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
            nameRow->addView(card.version);
            card.pill = new brls::Box(brls::Axis::ROW);
            card.pill->setHeight(20);
            card.pill->setPadding(0, 8, 0, 8);
            card.pill->setAlignItems(brls::AlignItems::CENTER);
            card.pill->setCornerRadius(10);
            card.pillText = makeLabel("", TEXT_BOLD, 11, CREAM);
            card.pill->addView(card.pillText);
            card.pill->setVisibility(brls::Visibility::GONE);
            nameRow->addView(card.pill);
            card.box->addView(nameRow);

            card.author = makeLabel("", TEXT, 15, MUTED);
            card.author->setWidth(250);
            card.author->setMarginTop(2);
            card.box->addView(card.author);

            card.box->registerClickAction(
                [this, slot](brls::View*)
                {
                    if (failed)
                        load(true);
                    else
                        openDetails(cards[slot].package);
                    return true;
                });
            card.box->addGestureRecognizer(new brls::TapGestureRecognizer(card.box));
            // Bordas da grade: em vez de sair dela, a grade anda uma fileira.
            if (r == ROWS - 1)
                card.box->registerAction("", brls::BUTTON_NAV_DOWN,
                    [this, slot](brls::View*) { return moveRows(1, slot); }, true, true, brls::SOUND_FOCUS_CHANGE);
            if (r == 0)
            {
                card.box->registerAction("", brls::BUTTON_NAV_UP,
                    [this, slot](brls::View*) { return moveRows(-1, slot); }, true, true, brls::SOUND_FOCUS_CHANGE);
                // Abaixo nao ha app (fileira final incompleta): vai para o ultimo da fileira.
                card.box->registerAction("", brls::BUTTON_NAV_DOWN,
                    [this, slot](brls::View*)
                    {
                        int below = slot + COLS;
                        if (cards[below].package >= 0 || cards[COLS].package < 0)
                            return false;
                        focusCard(below);
                        return true;
                    },
                    true, true, brls::SOUND_FOCUS_CHANGE);
            }
            line->addView(card.box);
            card.box->setVisibility(brls::Visibility::INVISIBLE);
        }
        grid->addView(line);
    }
    // Arrastar na grade rola as fileiras.
    grid->addGestureRecognizer(new brls::PanGestureRecognizer(
        [this](brls::PanGestureStatus status, brls::Sound*)
        {
            if (status.state != brls::GestureState::END)
                return;
            float dy = status.position.y - status.startPosition.y;
            int rows = -(int)std::lround(dy / 120.0f);
            if (rows)
                brls::sync([this, rows] { moveRows(rows, 0); });
        },
        brls::PanAxis::VERTICAL));

    message = makeLabel("", TEXT_BOLD, 20, MUTED);
    message->setPositionType(brls::PositionType::ABSOLUTE);
    message->setPositionTop(300);
    message->setPositionLeft(64);
    message->setWidth(1152);
    message->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    root->addView(grid);
    root->addView(message);

    // Rodape.
    auto* band = makeBand();
    addHint(band, "A", tr("Detalhes"), true);
    addHint(band, "Y", tr("Buscar"), false);
    addHint(band, "X", tr("Ordenar"), false);
    {
        auto* item = new brls::Box(brls::Axis::ROW);
        item->setAlignItems(brls::AlignItems::CENTER);
        item->setMarginLeft(26);
        item->addView(new ButtonIcon("L"));
        auto* r = new ButtonIcon("R");
        r->setMarginLeft(6);
        item->addView(r);
        auto* label = makeLabel(tr("Categoria"), TEXT_BOLD, 19, INK);
        label->setMarginLeft(10);
        item->addView(label);
        item->addGestureRecognizer(hintTap(brls::BUTTON_RB));
        band->addView(item);
    }
    addHint(band, "B", tr("Voltar"), false);
    addSpacer(band);
    updatedNote = makeLabel(tr("Homebrew App Store"), TEXT, 16, MUTED);
    band->addView(updatedNote);
    root->addView(band);

    toastBox = new brls::Box(brls::Axis::ROW);
    toastBox->setPositionType(brls::PositionType::ABSOLUTE);
    toastBox->setPositionTop(22);
    toastBox->setPositionRight(64);
    toastBox->setPadding(14, 22, 14, 22);
    toastBox->setCornerRadius(12);
    toastBox->setBackgroundColor(INK);
    toastLabel = makeLabel("", TEXT_BOLD, 20, CREAM);
    toastBox->addView(toastLabel);
    toastBox->setVisibility(brls::Visibility::GONE);
    root->addView(toastBox);

    root->registerAction(tr("Categoria"), brls::BUTTON_LB,
        [this](brls::View*)
        {
            setCategory(category - 1);
            return true;
        });
    root->registerAction(tr("Categoria"), brls::BUTTON_RB,
        [this](brls::View*)
        {
            setCategory(category + 1);
            return true;
        });
    root->registerAction(tr("Ordenar"), brls::BUTTON_X,
        [this](brls::View*)
        {
            cycleSort();
            return true;
        });
    root->registerAction(tr("Buscar"), brls::BUTTON_Y,
        [this](brls::View*)
        {
            search();
            return true;
        });
    // Reserva: se o foco nao estiver num cartao quando a loja falhar, A ainda tenta de novo.
    root->registerAction("", brls::BUTTON_A,
        [this](brls::View*)
        {
            if (!failed)
                return false;
            load(true);
            return true;
        },
        true);
    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [this](brls::View*)
        {
            if (!query.empty()) // B primeiro limpa a busca
            {
                query.clear();
                applyFilter(false);
                return true;
            }
            brls::Application::popActivity();
            return true;
        });

    // O primeiro cartao segura o foco enquanto carrega (invisivel, mas com as acoes).
    cards[0].box->setVisibility(brls::Visibility::INVISIBLE);
    refreshChips();
    subtitle->setText("");
    load(false);
    return root;
}
