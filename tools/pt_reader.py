"""Lector seguro de pesos .pt de PyTorch, sin necesitar PyTorch ni ejecutar nada del archivo."""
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


def write_string(f, s):
    b = s.encode("utf-8")
    f.write(struct.pack("<I", len(b)))
    f.write(b)
