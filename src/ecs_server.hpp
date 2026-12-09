#pragma once

// Codigo externo do loader do Atmosphere (ldr:shel 65000/65001): o HOME entrega
// o exefs de um programa (main + main.npdm) na hora em que ele vai ser aberto,
// sem arquivo nenhum em /atmosphere. Os arquivos saem de uma pasta local
// (ex.: romfs:/loader) e sao servidos por uma thread pequena, que termina sozinha
// assim que o loader do sistema terminar de ler.

#include <switch.h>

namespace ecs
{

// Registra a pasta como codigo do programa e comeca a servir os arquivos.
Result serve(u64 programId, const char* dir);

// Desfaz o registro (ex.: o applet nao chegou a abrir) e para a thread.
void cancel(u64 programId);

} // namespace ecs
