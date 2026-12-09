// Switch Home - substituto do HOME menu (launcher) para Atmosphere.
// Base: borealis (UI) sobre libnx.

#include <stdlib.h>

#include <borealis.hpp>

#include "home_activity.hpp"

int main(int argc, char* argv[])
{
    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);

    if (!brls::Application::init())
    {
        brls::Logger::error("Nao foi possivel iniciar o borealis");
        return EXIT_FAILURE;
    }

    brls::Application::createWindow("Switch Home");

    // O HOME nao deve fechar com START: o usuario so sai pelo proprio sistema.
    brls::Application::setGlobalQuit(false);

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
