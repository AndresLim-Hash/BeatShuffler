"""Icono y graficos del instalador:  python tools/instalador/graficos.py
Cuatro golpes de un loop; los dos del medio han cambiado de sitio, como la "ff" del logo. Fondo de la familia."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

INST = Path(__file__).resolve().parent / "windows"
BG, PANEL, EDGE, TXT, DIM = (12, 14, 18), (28, 32, 41), (43, 49, 61), (230, 234, 241), (139, 148, 166)
AZUL, NARANJA, VERDE, VIOLETA = (63, 200, 255), (255, 154, 60), (123, 224, 138), (183, 155, 255)
NEGRITA = r"C:\Windows\Fonts\segoeuib.ttf"


def fondo(w, h):
    im = Image.new("RGB", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        im.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(PANEL, BG)))
    return im.resize((w, h)).convert("RGBA")


def simbolo(n):
    """Cada golpe es una forma de onda: ataque alto a la izquierda y caida a la derecha."""
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    ancho, hueco = n * 0.052, n * 0.026
    x = n * 0.5 - (8 * ancho + 7 * hueco) / 2
    golpes = ((AZUL, 0.0, 0.52), (VERDE, -0.115, 0.40), (NARANJA, 0.115, 0.46), (VIOLETA, 0.0, 0.36))
    for color, sube, alto in golpes:
        for parte in (1.0, 0.42):
            h = n * alto * parte / 2
            y = n * (0.5 + sube)
            d.rounded_rectangle([x, y - h, x + ancho, y + h], radius=ancho / 2, fill=color + (255,))
            x += ancho + hueco
    return im


def icono(n):
    g = 1024
    im = fondo(g, g)
    s = simbolo(g)
    s = s.resize((round(g * 1.12),) * 2, Image.LANCZOS).crop((round(g * .06), round(g * .06), round(g * .06) + g, round(g * .06) + g))
    im.alpha_composite(Image.blend(Image.new("RGBA", (g, g)), s.filter(ImageFilter.GaussianBlur(g * 0.02)), 0.5))
    im.alpha_composite(s)
    ImageDraw.Draw(im).rounded_rectangle([4, 4, g - 5, g - 5], radius=g * 0.18, outline=EDGE + (255,), width=12)
    m = Image.new("L", (g, g), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, g - 1, g - 1], radius=g * 0.18, fill=255)
    im.putalpha(m)
    return im.resize((n, n), Image.LANCZOS)


def lateral(e):
    w, h = 164 * 4, 314 * 4
    im = fondo(w, h)
    im.alpha_composite(simbolo(w), (0, round(h * 0.10)))
    d = ImageDraw.Draw(im)
    f = ImageFont.truetype(NEGRITA, 96)
    trozos = (("Beat", TXT, 0), ("Shu", AZUL, 0), ("f", AZUL, -9), ("f", AZUL, 9), ("ler", AZUL, 0))
    x = (w - sum(d.textlength(t, font=f) for t, _, _ in trozos)) / 2
    for t, color, baja in trozos:
        d.text((x, h * 0.58 + baja), t, font=f, fill=color)
        x += d.textlength(t, font=f)
    f2 = ImageFont.truetype(NEGRITA, 36)
    b = "B L A C K P A N D A"
    d.text(((w - d.textlength(b, font=f2)) / 2, h * 0.69), b, font=f2, fill=DIM)
    for i, color in enumerate((AZUL, VERDE, NARANJA, VIOLETA)):
        d.rectangle([i * w / 4, h - 14, (i + 1) * w / 4, h], fill=color)
    return im.resize((round(164 * e), round(314 * e)), Image.LANCZOS).convert("RGB")


INST.mkdir(exist_ok=True)
tam = [16, 20, 24, 32, 40, 48, 64, 128, 256]
caps = [icono(n) for n in tam]
icono(512).save(INST.parent / "icono.png")      # el del programa suelto (CMakeLists)
caps[-1].save(INST / "beatshuffler.ico", sizes=[(n, n) for n in tam], append_images=caps[:-1])
for p in (100, 125, 150, 175, 200):
    lateral(p / 100).save(INST / f"lateral_{p}.bmp")
    m = Image.new("RGBA", (round(.55 * p),) * 2, BG + (255,)); m.alpha_composite(icono(m.width)); m.convert("RGB").save(INST / f"mini_{p}.bmp")
