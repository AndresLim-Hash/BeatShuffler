"""Convierte los pesos de ADTOF (Frame_RNN, version de PyTorch de X. Riley) al formato BSNN (float16)
que lee Source/dsp/HitListener.cpp y, si se pide, escribe las referencias de BeatShufflerHitListenerCheck.

Uso: python -B convert_adtof.py <carpeta src de ADTOF-pytorch> <salida.bsnn> [<audio.wav> <referencias.bsrf>]

Los pesos son de M. Zehren et al., CC BY-NC-SA 4.0 (ver models/ADTOF_LICENSE.txt).
"""
import struct
import sys

import numpy as np

sys.path.insert(0, sys.argv[1])
import torch

torch.set_num_threads(2)
from adtof_pytorch import (calculate_n_bins, create_frame_rnn_model, get_default_weights_path,
                           load_audio_for_model, load_pytorch_weights)


def half(x):
    return np.asarray(x, dtype=np.float32).astype(np.float16)


def text(f, s):
    b = s.encode()
    f.write(struct.pack("<i", len(b)) + b)


model = load_pytorch_weights(create_frame_rnn_model(calculate_n_bins()), get_default_weights_path(), strict=True).eval()
state = {k: v.numpy() for k, v in model.state_dict().items()}
out = {}
for b in range(2):
    for conv, norm in ((0, 2), (3, 5)):
        c, n = f"cnn_blocks.{b}.{conv}", f"cnn_blocks.{b}.{norm}"
        name = f"conv{b}{conv // 3}"
        out[f"{name}.w"] = state[f"{c}.weight"]
        out[f"{name}.b"] = state[f"{c}.bias"]
        # La normalizacion va despues de la ReLU: una ganancia y un desplazamiento por canal
        gain = state[f"{n}.weight"] / np.sqrt(state[f"{n}.running_var"] + 1e-3)
        out[f"{name}.gain"] = gain
        out[f"{name}.shift"] = state[f"{n}.bias"] - gain * state[f"{n}.running_mean"]
for g in range(3):
    for d, suffix in (("f", ""), ("b", "_reverse")):
        for p, q in (("wi", "weight_ih"), ("wh", "weight_hh"), ("bi", "bias_ih"), ("bh", "bias_hh")):
            out[f"gru{g}{d}.{p}"] = state[f"gru_layers.{g}.{q}_l0{suffix}"]
out["out.w"], out["out.b"] = state["output_layer.weight"], state["output_layer.bias"]

with open(sys.argv[2], "wb") as f:
    f.write(b"BSNN" + struct.pack("<ii", 1, 1))
    text(f, "adtof")
    f.write(struct.pack("<i", len(out)))
    for k, v in out.items():
        text(f, k)
        f.write(struct.pack("<i", v.ndim) + struct.pack(f"<{v.ndim}i", *v.shape))
        f.write(half(v).tobytes())
print("pesos:", sum(v.size for v in out.values()), "maximo", max(float(np.abs(v).max()) for v in out.values()))

if len(sys.argv) > 4:
    x = load_audio_for_model(sys.argv[3])
    with torch.inference_mode():
        exact = model(x).numpy()[0]
        # Los mismos pesos que lee el plugin (float16)
        for b in range(2):
            for conv, norm in ((0, 2), (3, 5)):
                name = f"conv{b}{conv // 3}"
                c, n = model.cnn_blocks[b][conv], model.cnn_blocks[b][norm]
                c.weight.data = torch.from_numpy(half(out[f"{name}.w"]).astype(np.float32))
                c.bias.data = torch.from_numpy(half(out[f"{name}.b"]).astype(np.float32))
                n.running_mean.zero_(); n.running_var.fill_(1.0); n.eps = 0.0
                n.weight.data = torch.from_numpy(half(out[f"{name}.gain"]).astype(np.float32))
                n.bias.data = torch.from_numpy(half(out[f"{name}.shift"]).astype(np.float32))
        for layer in list(model.gru_layers) + [model.output_layer]:
            for p in layer.parameters():
                p.data = torch.from_numpy(half(p.numpy()).astype(np.float32))
        y = model(x).numpy()[0]
    print("float16 frente a float32: diferencia maxima", float(np.abs(y - exact).max()))
    refs = {"features": x.numpy()[0, :, :, 0], "activations": y, "exact": exact}
    with open(sys.argv[4], "wb") as f:
        f.write(b"BSRF" + struct.pack("<i", len(refs)))
        for k, v in refs.items():
            text(f, k)
            f.write(struct.pack("<i", v.ndim) + struct.pack(f"<{v.ndim}i", *v.shape))
            f.write(v.astype("<f4").tobytes())
