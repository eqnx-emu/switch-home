#pragma once
// Tela "Em segundo plano": modulos de sistema de terceiros (sysmodules) instalados em
// /atmosphere/contents, se estao rodando, quanta RAM usam, parar/iniciar e ligar no boot.
// Processos do proprio Switch e do Atmosphere nao aparecem; os que o HOME/Atmosphere
// precisam aparecem protegidos (so leitura).

#include <borealis.hpp>

#include <cstdint>
#include <string>
#include <vector>

struct BackgroundModule
{
    uint64_t id = 0;
    std::string name;
    std::string note;    // subtitulo curto (ex.: "Ultrahand")
    std::string warning; // aviso mostrado antes de parar
    bool protectedRo    = false; // so leitura
    bool requiresReboot = false; // nao pode parar/iniciar com o console ligado
    bool running        = false;
    bool boot           = false;
    uint64_t ram        = 0;
};

class BackgroundActivity : public brls::Activity
{
  public:
    BackgroundActivity();
    ~BackgroundActivity() override;
    brls::View* createContentView() override;

  private:
    struct RowViews
    {
        brls::Box* row        = nullptr;
        brls::View* dot       = nullptr;
        brls::Label* name     = nullptr;
        brls::Label* ram      = nullptr;
        brls::Box* bootPill   = nullptr;
        brls::Label* bootText = nullptr;
    };

    std::vector<BackgroundModule> modules;
    std::vector<RowViews> rows;
    size_t focused = 0;

    brls::Label* memLabel   = nullptr;
    brls::View* memBar      = nullptr;
    brls::Label* memKeys    = nullptr;
    brls::Label* eyebrow    = nullptr;
    brls::Label* title      = nullptr;
    brls::Label* idLabel    = nullptr;
    brls::Label* ramValue   = nullptr;
    brls::Label* bootValue  = nullptr;
    brls::Label* warnLabel  = nullptr;
    brls::Box* actA         = nullptr;
    brls::Label* actAText   = nullptr;
    brls::Label* actASide   = nullptr;
    brls::Box* actX         = nullptr;
    brls::Label* actXText   = nullptr;
    brls::Label* hintAText  = nullptr;
    brls::Box* toastBox     = nullptr;
    brls::Label* toastLabel = nullptr;
    size_t toastDelay       = 0;
    brls::RepeatingTimer timer;

  public:
    // Usado pela barra de memoria (desenho).
    uint64_t memTotal = 0, memUsed = 0, memModules = 0;

  private:
    void refresh(bool readFlags = true);
    void updateRows();
    void updateDetail();
    void toggleRun(size_t index);
    void toggleBoot(size_t index);
    void toast(const std::string& text);
};
