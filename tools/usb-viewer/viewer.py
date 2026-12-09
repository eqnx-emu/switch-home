"""Switch Home - tela do Switch no PC pelo USB.

Uso:
  1. No Switch: Ajustes > Switch Home > Tela no PC pelo USB (ligado).
  2. Conecte o cabo USB-C no PC.
  3. Windows, so na primeira vez: instale o driver WinUSB no aparelho
     "Nintendo Switch" (VID 057E, PID 3000) com o Zadig (https://zadig.akeo.ie).
  4. pip install pyusb libusb-package pygame
  5. python viewer.py            (F11 tela cheia, S salva um PNG, Esc sai)
"""

import struct
import sys
import time

import pygame
import usb.core
import usb.util

try:  # traz a libusb pronta no Windows
    import libusb_package

    def find_device():
        return libusb_package.find(idVendor=0x057E, idProduct=0x3000)
except ImportError:
    def find_device():
        return usb.core.find(idVendor=0x057E, idProduct=0x3000)

MAGIC = b"SHV1"


def open_switch():
    dev = find_device()
    if dev is None:
        return None, None, None
    try:
        dev.set_configuration()
    except usb.core.USBError:
        pass  # ja configurado
    intf = dev.get_active_configuration()[(0, 0)]
    ep_out = usb.util.find_descriptor(
        intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
    ep_in = usb.util.find_descriptor(
        intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
    drain(ep_in)
    return dev, ep_out, ep_in


def drain(ep_in):
    """Descarta o resto de um quadro que ficou no meio (viewer fechado durante o envio)."""
    while True:
        try:
            ep_in.read(1 << 20, timeout=300)
        except usb.core.USBTimeoutError:
            return
        except usb.core.USBError:
            return


def read_exact(ep_in, size, timeout=3000):
    data = bytearray()
    while len(data) < size:
        chunk = ep_in.read(min(size - len(data), 1 << 20), timeout=timeout)
        if not chunk:
            raise IOError("leitura vazia")
        data += bytes(chunk)
    return bytes(data)


def grab(ep_out, ep_in):
    ep_out.write(b"SHRQ", timeout=1000)
    header = read_exact(ep_in, 16)
    if header[:4] != MAGIC:
        raise IOError("resposta desconhecida")
    width, height, size = struct.unpack("<III", header[4:])
    if size == 0:
        return None
    return width, height, read_exact(ep_in, size)


def main():
    pygame.init()
    screen = pygame.display.set_mode((1280, 720), pygame.RESIZABLE)
    pygame.display.set_caption("Switch Home - tela no PC")
    font = pygame.font.SysFont(None, 32)
    dev = ep_out = ep_in = None
    frame = None
    fullscreen = False
    frames, last = 0, time.time()

    while True:
        for event in pygame.event.get():
            if event.type == pygame.QUIT or (event.type == pygame.KEYDOWN and event.key == pygame.K_ESCAPE):
                return
            if event.type == pygame.KEYDOWN and event.key == pygame.K_F11:
                fullscreen = not fullscreen
                screen = pygame.display.set_mode((0, 0) if fullscreen else (1280, 720),
                                                 pygame.FULLSCREEN if fullscreen else pygame.RESIZABLE)
            if event.type == pygame.KEYDOWN and event.key == pygame.K_s and frame is not None:
                name = time.strftime("switch-%Y%m%d-%H%M%S.png")
                pygame.image.save(frame, name)
                print("salvo", name)

        if dev is None:
            dev, ep_out, ep_in = open_switch()
            if dev is None:
                screen.fill((20, 18, 26))
                text = font.render("Esperando o Switch no USB... (ligue em Ajustes > Tela no PC)", True, (240, 236, 226))
                screen.blit(text, text.get_rect(center=screen.get_rect().center))
                pygame.display.flip()
                time.sleep(1)
                continue

        try:
            result = grab(ep_out, ep_in)
        except (usb.core.USBError, IOError) as error:
            print("conexao perdida:", error)
            usb.util.dispose_resources(dev)
            dev = None
            continue

        if result:
            width, height, pixels = result
            frame = pygame.image.frombuffer(pixels, (width, height), "RGBA")
            target = screen.get_rect()
            scale = min(target.width / width, target.height / height)
            size = (int(width * scale), int(height * scale))
            screen.fill((0, 0, 0))
            screen.blit(pygame.transform.smoothscale(frame, size), frame.get_rect(size=size, center=target.center))
            pygame.display.flip()
            frames += 1
        else:
            # Captura recusada (jogo que bloqueia print): avisa e espera um pouco.
            notice = font.render("O Switch nao deixou capturar esta tela", True, (240, 236, 226), (20, 18, 26))
            screen.blit(notice, notice.get_rect(midbottom=(screen.get_rect().centerx, screen.get_rect().bottom - 24)))
            pygame.display.flip()
            time.sleep(0.25)
        if time.time() - last >= 1:
            pygame.display.set_caption(f"Switch Home - tela no PC ({frames} fps)")
            frames, last = 0, time.time()


if __name__ == "__main__":
    sys.exit(main())
