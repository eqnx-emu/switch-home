// Switch Home - substituto do HOME menu (launcher) para Atmosphere.
// Base: borealis (UI) sobre libnx.

#include <stdlib.h>

#include <switch.h>

#include <borealis.hpp>

#include "home_activity.hpp"
#include "updater.hpp"

int main(int argc, char* argv[])
{
    // Recursos (fontes, shaders): no .nro vem do romfs do proprio arquivo.
    // Instalado como HOME (exefs.nsp no lugar do qlaunch) o romfs do processo e o
    // do qlaunch original; troca pelo romfs.bin que o Release/OTA coloca no cartao.
    if (!envIsNso())
        romfsInit();
    else
    {
        romfsExit();
        if (R_FAILED(romfsMountFromFsdev(updater::ROMFS_PATH, 0, "romfs")))
            brls::Logger::error("romfs.bin ausente em {}", updater::ROMFS_PATH);
    }

    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);

    // Application::init() cria a plataforma e carrega traducoes/threads (nao chamar antes).
    if (!brls::Application::init())
    {
        brls::Logger::error("Nao foi possivel iniciar o borealis");
        return EXIT_FAILURE;
    }

    brls::Application::createWindow("Switch Home");

    // O HOME nao deve fechar com START: o usuario so sai pelo proprio sistema.
    brls::Application::setGlobalQuit(false);

    // Borda azul de foco mais fina que o padrao do borealis.
    brls::getStyle().addMetric("brls/highlight/stroke_width", 3.0f);

    // Fontes do visual (copiadas em romfs-src/fonts). Sem elas, o borealis usa a fonte padrao.
    const std::string resources = BRLS_RESOURCES;
    brls::Application::loadFontFromFile("switch-home/display", resources + "fonts/big_shoulders_900.ttf");
    brls::Application::loadFontFromFile("switch-home/display-bold", resources + "fonts/big_shoulders_700.ttf");
    brls::Application::loadFontFromFile("switch-home/text", resources + "fonts/hanken_grotesk_600.ttf");
    brls::Application::loadFontFromFile("switch-home/text-bold", resources + "fonts/hanken_grotesk_700.ttf");

    brls::Application::pushActivity(new HomeActivity());

    while (brls::Application::mainLoop())
        ;

    return EXIT_SUCCESS;
}
