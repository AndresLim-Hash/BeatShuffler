"""
Convierte nuestro modelo HTDemucs de bateria (5 stems: kick, caja, hi-hat,
toms, platos; entrenado en D:\\BeatShufflerData\\train) al formato BSNN que lee
el plugin, sin necesitar PyTorch. Reutiliza el lector seguro de .pt de
convert_larsnet.py.

Uso:  python -I convert_htdemucs.py <modelo_N.pt> <salida.bsnn>

Un solo bloque "htdemucs" con todos los tensores del state_dict en float16
(medido: la calidad es la misma que en float32, +-0,1 dB). La arquitectura no
va en el archivo: el C++ la conoce y comprueba la forma de cada tensor al cargar.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from convert_larsnet import load_checkpoint, write_string  # noqa: E402


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    tensors = load_checkpoint(sys.argv[1])
    with open(sys.argv[2], "wb") as f:
        f.write(b"BSNN")
        f.write(struct.pack("<II", 1, 1))
        write_string(f, "htdemucs")
        f.write(struct.pack("<I", len(tensors)))
        params = 0
        for name, (size, data) in tensors.items():
            write_string(f, name)
            f.write(struct.pack("<I", len(size)))
            for d in size:
                f.write(struct.pack("<I", d))
            f.write(struct.pack(f"<{len(data)}e", *data))
            params += len(data)
    print(f"htdemucs: {len(tensors)} tensores, {params} parametros")
    return 0


if __name__ == "__main__":
    sys.exit(main())
