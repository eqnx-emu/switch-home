#pragma once
// Musica de fundo do HOME: toca em loop um .wav (PCM 16 bits, 48 kHz) do cartao SD.
// Pausa sozinha quando um jogo/applet esta na frente.

#include <string>

namespace music
{

// Comeca a tocar o arquivo. Devolve texto de erro (vazio se deu certo).
std::string start(const std::string& path);
void stop();
bool playing();
// O HOME voltou para a frente: retoma na hora (sem esperar a proxima conferida).
void wake();

} // namespace music
