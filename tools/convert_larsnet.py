"""
Convierte los checkpoints de LarsNet (.pth de PyTorch) al formato BSNN que lee
el plugin, sin necesitar PyTorch.

El .pth es un zip con un pickle (data.pkl) y los datos crudos de cada tensor.
El pickle se lee con un Unpickler restringido: solo reconoce las pocas clases
que usa PyTorch para describir tensores, asi que no ejecuta codigo del archivo.

Uso:  python -I convert_larsnet.py <carpeta pretrained_larsnet_models> <salida.bsnn>

Formato BSNN (little endian):
  "BSNN" u32 version=1 u32 numNets
  por red:   u32 len, nombre utf8, u32 numTensores
  por tensor: u32 len, nombre utf8, u32 ndim, u32 dims[ndim], float16 datos[]
Las BatchNorm se guardan ya reducidas a escala y desplazamiento
(<capa>.scale, <capa>.shift).
"""
import array
import math
import pickle
import struct
import sys
import zipfile
from collections import OrderedDict

STEMS = ["kick", "snare", "toms", "hihat", "cymbals"]


class StorageRef:
    def __init__(self, dtype, key):
        self.dtype = dtype
        self.key = key


class TensorRef:
    def __init__(self, storage, offset, size, stride):
        self.storage = storage
        self.offset = offset
        self.size = tuple(size)
        self.stride = tuple(stride)


def rebuild_tensor(storage, offset, size, stride, *rest):
    return TensorRef(storage, offset, size, stride)


def rebuild_parameter(tensor, *rest):
    return tensor


class StorageType:
    def __init__(self, name):
        self.name = name


ALLOWED = {
    ("collections", "OrderedDict"): OrderedDict,
    ("torch._utils", "_rebuild_tensor_v2"): rebuild_tensor,
    ("torch._utils", "_rebuild_parameter"): rebuild_parameter,
}


class SafeUnpickler(pickle.Unpickler):
    def find_class(self, module, name):
        if (module, name) in ALLOWED:
            return ALLOWED[(module, name)]
        if module == "torch" and name.endswith("Storage"):
            return StorageType(name)
        raise pickle.UnpicklingError(f"clase no permitida: {module}.{name}")

    def persistent_load(self, pid):
        # ('storage', tipo, clave, dispositivo, numel)
        if not (isinstance(pid, tuple) and pid and pid[0] == "storage"):
            raise pickle.UnpicklingError("referencia persistente desconocida")
        stype = pid[1]
        return StorageRef(stype.name if isinstance(stype, StorageType) else str(stype), str(pid[2]))


def load_checkpoint(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        pkl = next(n for n in names if n.endswith("data.pkl"))
        prefix = pkl[: -len("data.pkl")]
        obj = SafeUnpickler(z.open(pkl)).load()
        state = obj["model_state_dict"] if "model_state_dict" in obj else obj
        tensors = OrderedDict()
        for name, t in state.items():
            if not isinstance(t, TensorRef):
                continue
            if t.storage.dtype not in ("FloatStorage",):
                if name.endswith("num_batches_tracked"):
                    continue
                raise ValueError(f"{name}: tipo {t.storage.dtype} no soportado")
            raw = z.read(prefix + "data/" + t.storage.key)
            buf = array.array("f")
            buf.frombytes(raw)
            if sys.byteorder != "little":
                buf.byteswap()
            n = math.prod(t.size) if t.size else 1
            # Los tensores de LarsNet son contiguos; comprobarlo.
            expected = []
            acc = 1
            for d in reversed(t.size):
                expected.insert(0, acc)
                acc *= d
            if t.size and tuple(expected) != t.stride:
                raise ValueError(f"{name}: tensor no contiguo")
            tensors[name] = (t.size, buf[t.offset : t.offset + n])
        return tensors


def fold_batchnorms(tensors, eps=1e-5):
    out = OrderedDict()
    bns = set()
    for name in tensors:
        if name.endswith(".running_mean"):
            bns.add(name[: -len(".running_mean")])
    for name, (size, data) in tensors.items():
        base = name.rsplit(".", 1)[0]
        if base in bns:
            continue
        out[name] = (size, data)
    for bn in sorted(bns):
        g = tensors[bn + ".weight"][1]
        b = tensors[bn + ".bias"][1]
        m = tensors[bn + ".running_mean"][1]
        v = tensors[bn + ".running_var"][1]
        scale = array.array("f", (g[i] / math.sqrt(v[i] + eps) for i in range(len(g))))
        shift = array.array("f", (b[i] - m[i] * scale[i] for i in range(len(g))))
        out[bn + ".scale"] = ((len(g),), scale)
        out[bn + ".shift"] = ((len(g),), shift)
    return out


def write_string(f, s):
    b = s.encode("utf-8")
    f.write(struct.pack("<I", len(b)))
    f.write(b)


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    folder, outPath = sys.argv[1], sys.argv[2]
    with open(outPath, "wb") as f:
        f.write(b"BSNN")
        f.write(struct.pack("<II", 1, len(STEMS)))
        for stem in STEMS:
            path = f"{folder}/{stem}/pretrained_{stem}_unet.pth"
            tensors = fold_batchnorms(load_checkpoint(path))
            write_string(f, stem)
            f.write(struct.pack("<I", len(tensors)))
            params = 0
            for name, (size, data) in tensors.items():
                write_string(f, name)
                f.write(struct.pack("<I", len(size)))
                for d in size:
                    f.write(struct.pack("<I", d))
                half = struct.pack(f"<{len(data)}e", *data)
                f.write(half)
                params += len(data)
            print(f"{stem}: {len(tensors)} tensores, {params} parametros")
    return 0


if __name__ == "__main__":
    sys.exit(main())
