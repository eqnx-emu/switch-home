# Tela do Switch no PC (USB)

Mostra a tela do Switch numa janela do PC pelo cabo USB-C. Não precisa de placa de captura.

## Como usar

1. No Switch, abra **Ajustes > Switch Home** e ligue **Tela no PC pelo USB**.
2. Ligue o cabo USB-C do Switch no PC.
3. Só no Windows, e só na primeira vez: abra o [Zadig](https://zadig.akeo.ie). Em *Options*, marque *List All Devices* e escolha **Nintendo Switch** (USB ID `057E 3000`). Instale o driver **WinUSB**.
4. Instale as dependências e abra o viewer:

```
pip install pyusb libusb-package pygame
python viewer.py
```

Teclas: **F11** liga e desliga a tela cheia, **S** salva um PNG e **Esc** fecha.

## Limites

- A imagem chega em 1280×720 e é ampliada na janela. Não tem som.
- O Switch envia um quadro por pedido, e o PC pede o próximo quadro logo em seguida. A taxa depende do cabo. Com USB 2.0, espere poucos quadros por segundo.
- Enquanto a opção está ligada, o Switch Home ocupa a porta USB. DBI e Goldleaf não conseguem usar o USB nesse tempo. Desligue a opção antes de instalar algo por cabo.

## Protocolo

1. O PC envia `SHRQ` (4 bytes) no endpoint de saída.
2. O Switch responde com um cabeçalho de 16 bytes: `SHV1`, depois largura, altura e tamanho, cada um como `uint32` little-endian.
3. Em seguida vêm os pixels RGBA. Se o tamanho for 0, a captura falhou e o PC pede de novo.
