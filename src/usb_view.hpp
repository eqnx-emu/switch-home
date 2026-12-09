#pragma once
// Tela no PC pelo USB: o visualizador do PC (tools/usb-viewer) pede um quadro,
// o HOME captura a tela (caps:sc) e manda a imagem RGBA 1280x720 de volta.
//
// Protocolo (bulk, interface 0 do usbComms):
//   PC -> Switch: "SHRQ" (4 bytes) pede um quadro
//   Switch -> PC: cabecalho 16 bytes {"SHV1", largura, altura, tamanho} + pixels RGBA

#include <string>

namespace usbview
{

// Liga o servico USB e a thread que responde aos pedidos. Devolve erro em texto.
std::string start();
void stop();
bool running();

} // namespace usbview
