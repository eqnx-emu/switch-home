#pragma once
// Pecas visuais comuns do Switch Home: paleta do tema, fontes, rotulos e paineis.

#include <borealis.hpp>

#include "i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <sys/stat.h>

namespace ui
{

// Paleta do tema atual. Trocada por applyTheme() antes da tela ser montada.
// Reduz uma imagem RGBA para caber em maxSide, pela media de cada bloco de pixels.
// Devolve nullptr (e nao mexe em nada) quando ja cabe; o resultado e liberado com free().
inline unsigned char* shrinkRGBA(const unsigned char* src, int width, int height, int maxSide, int& outW, int& outH)
{
    if (!src || width <= 0 || height <= 0 || (width <= maxSide && height <= maxSide))
        return nullptr;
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
            // Media ponderada pelo alfa: borda transparente nao escurece a cor.
            uint32_t r = 0, g = 0, b = 0, alpha = 0, count = 0;
            for (int sy = y0; sy < y1; sy++)
            {
                const unsigned char* p = src + ((size_t)sy * width + x0) * 4;
                for (int sx = x0; sx < x1; sx++, p += 4)
                {
                    r += p[0] * p[3];
                    g += p[1] * p[3];
                    b += p[2] * p[3];
                    alpha += p[3];
                    count++;
                }
            }
            unsigned char* out = dst + ((size_t)y * outW + x) * 4;
            out[0] = alpha ? (unsigned char)(r / alpha) : 0;
            out[1] = alpha ? (unsigned char)(g / alpha) : 0;
            out[2] = alpha ? (unsigned char)(b / alpha) : 0;
            out[3] = (unsigned char)(alpha / count);
        }
    }
    return dst;
}

inline NVGcolor CREAM;
inline NVGcolor INK;
inline NVGcolor MUTED;
inline NVGcolor BAND;
inline NVGcolor SURFACE;

inline void applyTheme(bool dark)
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
        MUTED   = nvgRGB(0x5a, 0x55, 0x4a);
        BAND    = nvgRGB(0xd9, 0xd1, 0xbd);
        SURFACE = nvgRGB(0xe6, 0xdf, 0xcc);
    }
}

inline const char* THEME_FILE = "sdmc:/switch/switch-home/theme.txt";

inline bool readDarkTheme()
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

inline void writeDarkTheme(bool dark)
{
    ::mkdir("sdmc:/switch/switch-home", 0777);
    FILE* file = std::fopen(THEME_FILE, "w");
    if (!file)
        return;
    std::fputs(dark ? "dark\n" : "light\n", file);
    std::fclose(file);
}

// Retrato da paleta atual, para trocar o tema com a tela ja montada.
struct Palette
{
    NVGcolor cream, ink, muted, band, surface;
};

inline Palette palette() { return { CREAM, INK, MUTED, BAND, SURFACE }; }

// Troca uma cor da paleta antiga pela nova, mantendo a transparencia original.
// Cores fora da paleta (capas, cores de jogos, transparente) ficam como estao.
inline NVGcolor remapColor(NVGcolor color, const Palette& from, const Palette& to)
{
    const NVGcolor src[] = { from.cream, from.ink, from.muted, from.band, from.surface };
    const NVGcolor dst[] = { to.cream, to.ink, to.muted, to.band, to.surface };
    const float tol      = 1.0f / 512.0f;
    auto pure = [](NVGcolor c)
    {
        bool white = c.r > 0.999f && c.g > 0.999f && c.b > 0.999f;
        bool black = c.r < 0.001f && c.g < 0.001f && c.b < 0.001f;
        return white || black;
    };
    for (int i = 0; i < 5; i++)
    {
        // Branco e preto puros sao cores fixas (monogramas, veus): nunca remapeia.
        if (pure(src[i]))
            continue;
        if (std::fabs(color.r - src[i].r) < tol && std::fabs(color.g - src[i].g) < tol
            && std::fabs(color.b - src[i].b) < tol)
        {
            NVGcolor out = dst[i];
            out.a        = color.a;
            return out;
        }
    }
    return color;
}

// Recolore a arvore de views (fundo, borda, linha e texto) da paleta antiga para a nova.
inline void recolorTree(brls::View* view, const Palette& from, const Palette& to)
{
    if (!view)
        return;
    auto map = [&](NVGcolor c) { return remapColor(c, from, to); };
    view->remapColors(map);
    if (auto* label = dynamic_cast<brls::Label*>(view))
        label->setTextColor(map(label->getTextColor()));
    if (auto* box = dynamic_cast<brls::Box*>(view))
        for (auto* child : box->getChildren())
            recolorTree(child, from, to);
}

inline const std::string DISPLAY      ="switch-home/display";
inline const std::string DISPLAY_BOLD = "switch-home/display-bold";
inline const std::string TEXT         = "switch-home/text";
inline const std::string TEXT_BOLD    = "switch-home/text-bold";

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

inline brls::Label* makeLabel(const std::string& text, const std::string& font, float size, NVGcolor color)
{
    auto* label = new UiLabel(font);
    label->setText(text);
    label->setFontSize(size);
    label->setTextColor(color);
    label->setSingleLine(true);
    label->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    return label;
}

inline std::string upper(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char)std::toupper(c); });
    return value;
}

// Caixa alta com espaco entre as letras (o Label nao tem espacamento de letras).
inline std::string spaced(const std::string& value)
{
    std::string out;
    for (char c : upper(value))
    {
        if (!out.empty())
            out += ' ';
        out += c == ' ' ? std::string("  ") : std::string(1, c);
    }
    return out;
}

inline std::string initials(const std::string& value)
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

inline NVGcolor colorFor(uint64_t id)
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

inline std::string formatSize(uint64_t bytes)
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
    if (!i18n::english()) // decimal com virgula so em portugues
        std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

inline std::string formatPlaytime(uint64_t minutes)
{
    char text[32];
    if (minutes < 60)
        std::snprintf(text, sizeof text, "%u min", (unsigned)minutes);
    else
        std::snprintf(text, sizeof text, "%uh %02um", (unsigned)(minutes / 60), (unsigned)(minutes % 60));
    return text;
}

inline std::string formatDate(uint64_t posix)
{
    std::time_t when = (std::time_t)posix;
    std::tm local {};
    localtime_r(&when, &local);
    static const char* months[]   = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
    static const char* monthsEn[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    char text[32];
    if (i18n::english())
        std::snprintf(text, sizeof text, "%s %d, %d", monthsEn[local.tm_mon], local.tm_mday, local.tm_year + 1900);
    else
        std::snprintf(text, sizeof text, "%d %s %d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900);
    return text;
}

// Desenha uma textura compartilhada no tamanho atual da view, com cantos arredondados.
// Nao e dona da textura: as texturas vivem em HomeGame::texture.
class TextureView : public brls::View
{
  public:
    TextureView(int texture, float radius)
        : texture(texture)
        , radius(radius)
    {
    }

    void setTexture(int value)
    {
        texture = value;
        brls::Application::requestFrame();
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
    int texture;
    float radius;
};

// Simbolo da fonte do sistema (NintendoExt, carregada pelo borealis como FONT_SWITCH_ICONS)
// para cada tecla das dicas; nullptr se a tecla nao tiver simbolo. Os mesmos codigos que o
// borealis usa nas dicas dele (hint.cpp) e o HOME original mostra no rodape.
inline const char* buttonGlyph(const std::string& key)
{
    if (key == "A") return "";
    if (key == "B") return "";
    if (key == "X") return "";
    if (key == "Y") return "";
    if (key == "L") return "";
    if (key == "R") return "";
    if (key == "ZL") return "";
    if (key == "ZR") return "";
    if (key == "+") return "";
    if (key == "-") return "";
    if (key == "<>") return ""; // direcional com as setas esquerda e direita
    return nullptr;
}

// Icone de botao do controle: o simbolo do sistema na cor do texto, como no rodape da HOME
// original. Sem a fonte do sistema (ou tecla sem simbolo), desenha a mao: circulo (A, B, X, Y)
// ou pilula (L, R...) preenchido com a cor do texto e a letra vazada.
class ButtonIcon : public brls::View
{
  public:
    explicit ButtonIcon(const std::string& key)
        : key(key)
    {
        float h = 30;
        float w = key.size() > 1 || key == "L" || key == "R" ? 40 : 30;
        const char* glyph = buttonGlyph(key);
        int icons         = brls::Application::getFont(brls::FONT_SWITCH_ICONS);
        NVGcontext* vg    = brls::Application::getNVGContext();
        if (glyph && icons != brls::FONT_INVALID && vg)
        {
            // Largura do simbolo na fonte (L, ZL e o direcional nao sao quadrados).
            nvgSave(vg);
            nvgFontFaceId(vg, icons);
            nvgFontSize(vg, GLYPH_SIZE);
            float advance = nvgTextBounds(vg, 0, 0, glyph, nullptr, nullptr);
            nvgRestore(vg);
            if (advance > 0)
            {
                this->glyph = glyph;
                this->face  = icons;
                w           = std::ceil(advance);
            }
        }
        setDimensions(w, h);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (glyph)
        {
            nvgFontFaceId(vg, face);
            nvgFontSize(vg, GLYPH_SIZE);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, a(INK));
            nvgText(vg, x + width / 2, y + height / 2, glyph, nullptr);
            return;
        }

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
    static constexpr float GLYPH_SIZE = 32; // o simbolo ocupa ~30 px de altura, como o icone antigo
    std::string key;
    const char* glyph = nullptr;
    int face          = brls::FONT_INVALID;
};

// Botao do controle de cada icone das dicas; -1 se nao for um botao.
inline int hintButton(const std::string& key)
{
    if (key == "A") return brls::BUTTON_A;
    if (key == "B") return brls::BUTTON_B;
    if (key == "X") return brls::BUTTON_X;
    if (key == "Y") return brls::BUTTON_Y;
    if (key == "+") return brls::BUTTON_START;
    if (key == "-") return brls::BUTTON_BACK;
    if (key == "L") return brls::BUTTON_LB;
    if (key == "R") return brls::BUTTON_RB;
    if (key == "ZL") return brls::BUTTON_LT;
    if (key == "ZR") return brls::BUTTON_RT;
    return -1;
}

// Toque numa dica = apertar o botao: roda a acao da view focada ou de um pai, como
// o borealis faz no controle, mas sem o "primeiro A so troca o modo de entrada".
inline void pressHintButton(int button)
{
    // Em transicao (fade de push/pop) o toque ainda chega na tela que sai, mas o
    // foco ja e da de baixo: o controle fica bloqueado nessa hora, o toque tambem.
    if (brls::Application::isInputBlocks())
        return;
    auto stack = brls::Application::getActivitiesStack();
    if (stack.empty())
        return;
    brls::View* view = brls::Application::getCurrentFocus();
    if (!view || view->getParentActivity() != stack.back())
        view = stack.back()->getContentView();
    while (view)
    {
        for (auto& action : view->getActions())
        {
            if (action->getType() != brls::ACTION_GAMEPAD || action->getButton() != button || !action->isAvailable())
                continue;
            if (action->getActionListener()(view))
            {
                brls::Application::getAudioPlayer()->play(action->getSound());
                return;
            }
        }
        view = view->getParent();
    }
}

// Tap que aperta o botao. Sem foco nem pulso; a acao roda depois do toque (sync),
// porque ela pode fechar a tela da propria dica no meio do processamento do toque.
inline brls::TapGestureRecognizer* hintTap(int button)
{
    return new brls::TapGestureRecognizer(
        [button](brls::TapGestureStatus status, brls::Sound*)
        {
            if (status.state == brls::GestureState::END)
                brls::sync([button] { pressHintButton(button); });
        });
}

// Dica de rodape tocavel: icone + texto numa Box (o hitTest so acha Box ou view
// focavel); tocar aperta o botao. Teclas sem botao ("<>") ficam so como dica.
inline brls::Box* touchHint(const std::string& key, brls::Label* label, float gap)
{
    auto* box = new brls::Box(brls::Axis::ROW);
    box->setAlignItems(brls::AlignItems::CENTER);
    box->addView(new ButtonIcon(key));
    label->setMarginLeft(gap);
    box->addView(label);
    int button = hintButton(key);
    if (button >= 0)
        box->addGestureRecognizer(hintTap(button));
    return box;
}

// Icone de traco dos atalhos da aba Sistema, desenhado em codigo (grade 24x24 escalada).
class TileIcon : public brls::View
{
  public:
    explicit TileIcon(const std::string& kind, bool danger = false)
        : kind(kind)
        , danger(danger)
    {
        setDimensions(30, 30);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        const float s = width / 24.0f;
        auto X        = [&](float v) { return x + v * s; };
        auto Y        = [&](float v) { return y + v * s; };
        NVGcolor color = danger ? nvgRGB(0xff, 0x8a, 0x7a) : INK;
        nvgStrokeColor(vg, a(color));
        nvgStrokeWidth(vg, 2.0f * s);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        auto line = [&](float x1, float y1, float x2, float y2)
        {
            nvgBeginPath(vg);
            nvgMoveTo(vg, X(x1), Y(y1));
            nvgLineTo(vg, X(x2), Y(y2));
            nvgStroke(vg);
        };
        auto circle = [&](float cx, float cy, float r)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, X(cx), Y(cy), r * s);
            nvgStroke(vg);
        };
        auto dot = [&](float cx, float cy, float r)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, X(cx), Y(cy), r * s);
            nvgFillColor(vg, a(color));
            nvgFill(vg);
        };
        auto rect = [&](float rx, float ry, float rw, float rh, float rr)
        {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, X(rx), Y(ry), rw * s, rh * s, rr * s);
            nvgStroke(vg);
        };
        auto arc = [&](float cx, float cy, float r, float a0, float a1)
        {
            nvgBeginPath(vg);
            nvgArc(vg, X(cx), Y(cy), r * s, a0, a1, NVG_CW);
            nvgStroke(vg);
        };
        const float PI = NVG_PI;

        if (kind == "grid")
        {
            rect(3, 3, 7, 7, 1.5f);
            rect(14, 3, 7, 7, 1.5f);
            rect(3, 14, 7, 7, 1.5f);
            rect(14, 14, 7, 7, 1.5f);
        }
        else if (kind == "image")
        {
            // Foto: moldura, sol e montanha.
            rect(3, 3, 18, 18, 2);
            circle(8.5f, 8.5f, 1.5f);
            nvgBeginPath(vg);
            nvgMoveTo(vg, X(21), Y(15));
            nvgLineTo(vg, X(16), Y(10));
            nvgLineTo(vg, X(5), Y(21));
            nvgStroke(vg);
        }
        else if (kind == "pad")
        {
            rect(2, 7, 20, 11, 5.5f);
            line(7, 10.5f, 7, 14.5f);
            line(5, 12.5f, 9, 12.5f);
            dot(15.5f, 11.5f, 1.1f);
            dot(18, 13.5f, 1.1f);
        }
        else if (kind == "user")
        {
            circle(12, 8, 4);
            arc(12, 21, 8, PI, 2 * PI);
        }
        else if (kind == "gear")
        {
            circle(12, 12, 3);
            circle(12, 12, 7);
            for (int i = 0; i < 8; i++)
            {
                float ang = i * PI / 4;
                line(12 + 7 * cosf(ang), 12 + 7 * sinf(ang), 12 + 10 * cosf(ang), 12 + 10 * sinf(ang));
            }
        }
        else if (kind == "chip")
        {
            rect(5, 5, 14, 14, 2);
            rect(9.5f, 9.5f, 5, 5, 0.5f);
            for (float p : { 9.5f, 14.5f })
            {
                line(p, 2, p, 5);
                line(p, 19, p, 22);
                line(2, p, 5, p);
                line(19, p, 22, p);
            }
        }
        else if (kind == "globe")
        {
            circle(12, 12, 9);
            line(3, 12, 21, 12);
            nvgBeginPath(vg);
            nvgEllipse(vg, X(12), Y(12), 4 * s, 9 * s);
            nvgStroke(vg);
        }
        else if (kind == "smile")
        {
            circle(12, 12, 9);
            dot(9, 10, 1.1f);
            dot(15, 10, 1.1f);
            arc(12, 12, 4.5f, 0.2f * PI, 0.8f * PI);
        }
        else if (kind == "moon")
        {
            // Lua crescente: circulo (12,12) r9 menos o circulo (17,7) r7.
            // Pontas em (20.97,12.77) e (11.23,3.03); angulos pre-calculados.
            nvgBeginPath(vg);
            nvgArc(vg, X(12), Y(12), 9 * s, 0.0857f, 4.627f, NVG_CW);
            nvgArc(vg, X(17), Y(7), 7 * s, 3.744f, 0.968f, NVG_CCW);
            nvgClosePath(vg);
            nvgStroke(vg);
        }
        else if (kind == "restart")
        {
            // Seta circular no sentido horario (estilo Feather "rotate-cw").
            nvgBeginPath(vg);
            nvgArc(vg, X(12), Y(12), 9 * s, 0.340f, 5.498f, NVG_CW);
            nvgLineTo(vg, X(23), Y(10));
            nvgStroke(vg);
            nvgBeginPath(vg);
            nvgMoveTo(vg, X(23), Y(4));
            nvgLineTo(vg, X(23), Y(10));
            nvgLineTo(vg, X(17), Y(10));
            nvgStroke(vg);
        }
        else if (kind == "power")
        {
            line(12, 3, 12, 11);
            arc(12, 13, 8, -0.5f * PI + 0.75f, 1.5f * PI - 0.75f);
        }
        else if (kind == "gauge")
        {
            // Velocimetro: meio arco, ponteiro e eixo.
            arc(12, 15, 9, PI, 2 * PI);
            line(3, 15, 3, 18);
            line(21, 15, 21, 18);
            line(12, 15, 17, 9);
            dot(12, 15, 1.4f);
        }
        else if (kind == "bars")
        {
            // Grafico de barras: tres colunas sobre a linha de base.
            line(5, 20, 5, 11);
            line(11, 20, 11, 5);
            line(17, 20, 17, 13);
            line(2, 20, 22, 20);
        }
        else if (kind == "download")
        {
            line(12, 3, 12, 15);
            line(7, 10, 12, 15);
            line(17, 10, 12, 15);
            line(4, 20, 20, 20);
        }
        else if (kind == "phone")
        {
            // Celular: corpo arredondado e o traco do botao embaixo.
            rect(6.5f, 2, 11, 20, 2.5f);
            line(10.5f, 18, 13.5f, 18);
        }
    }

  private:
    std::string kind;
    bool danger;
};

// Aceita o titulo em portugues ou ja traduzido.
inline std::string tileIconFor(const std::string& title)
{
    static const char* const map[][2] = { { "Album", "image" }, { "hbmenu", "grid" }, { "Controles", "pad" },
        { "Usuario", "user" }, { "Ajustes", "gear" }, { "Modulos", "chip" }, { "Desempenho", "gauge" },
        { "Navegador", "globe" }, { "Mii", "smile" }, { "Dormir", "moon" }, { "Reiniciar", "restart" },
        { "Desligar", "power" }, { "Energia", "power" }, { "Estatisticas", "bars" }, { "Atualizar", "download" }, { "Celular", "phone" } };
    for (const auto& entry : map)
        if (title == entry[0] || title == tr(entry[0]))
            return entry[1];
    return "";
}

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


} // namespace ui
