"""
Convierte la red grande de separacion (HT-RoFormer de 6 pistas: kick, caja, hi-hat,
toms, platos y percusion, afinada con datos_v4) al formato BSNN que lee el plugin.

Uso:  python convert_roformer.py <mejor.pt> <salida.bsnn>      (necesita torch y numpy)

Un solo bloque "roformer" en float16. Los sesgos que comparten todas las atenciones
se guardan una sola vez; la arquitectura la conoce el C++ (Source/dsp/RoformerNet.cpp).
"""
import re
import struct
import sys

import numpy as np
import torch

COMPARTIDOS = (                                  # cual de los cuatro sesgos comunes usa cada capa
    (r"\.to_qkv\.bias$", "linear_62_bias_0"),
    (r"\.to_out\.0\.bias$", "linear_64_bias_0"),
    (r"_cross\.out\.bias$", "linear_64_bias_0"),
    (r"_cross\.q\.bias$", "linear_78_bias_0"),
    (r"_cross\.kv\.bias$", "linear_79_bias_0"),
)


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    sd = torch.load(sys.argv[1], map_location="cpu", weights_only=True)
    guardar = {}
    for nombre, t in sd.items():
        if nombre.endswith("rotary_embed.freqs"):
            continue
        comun = next((c for patron, c in COMPARTIDOS if re.search(patron, nombre)), None)
        if comun is not None:
            assert torch.equal(t, sd[comun]), f"{nombre} no coincide con {comun}"
            continue
        guardar[nombre] = t.float().numpy()

    params = 0
    with open(sys.argv[2], "wb") as f:
        def cadena(s):
            b = s.encode()
            f.write(struct.pack("<I", len(b)) + b)
        f.write(b"BSNN" + struct.pack("<II", 1, 1))
        cadena("roformer")
        f.write(struct.pack("<I", len(guardar)))
        for nombre, a in guardar.items():
            assert np.abs(a).max() < 65504, nombre
            cadena(nombre)
            f.write(struct.pack("<I", a.ndim) + struct.pack(f"<{a.ndim}I", *a.shape))
            f.write(a.astype("<f2").tobytes())
            params += a.size
    print(f"roformer: {len(guardar)} tensores, {params} parametros")
    return 0


if __name__ == "__main__":
    sys.exit(main())
