"""Pack OPUS-MT en-vi for PS5. Requires numpy, onnx and sentencepiece.
Only --download uses the network. All source files are pinned and verified.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import urllib.request
import zlib

import numpy as np
import onnx
import sentencepiece as sp

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "build/opus"
OUTPUT = ROOT / "release/thuyetminh/models/mt/opus-en-vi.bin"
REPO = "https://huggingface.co/onnx-community/opus-mt-en-vi-ONNX"
REV = "a3af1aa418bd2fe04d25aa647bd0d157f5a803f7"
FILES = {
    "onnx/encoder_model.onnx": "8bf53bd0d75673711745d67be5a0a69a61796854ba833991ea10ca94e282fa81",
    "onnx/decoder_model.onnx": "68fa7e922101455038fe39c04adee539347d8cb1af20dc063740bd1c5e495864",
    "source.spm": "fdd9ab486ca8ea060967105e30db7d8928729c78a67448711d2dd7c3153b37cd",
    "vocab.json": "bcc8bbafeb0b6b58fecf244f8da996da9aa45dbea7871164f9c8ce480507f9fe",
}


def check_files(download):
    SOURCE.mkdir(parents=True, exist_ok=True)
    for name, digest in FILES.items():
        path = SOURCE / Path(name).name
        if download and not path.exists():
            temp = path.with_suffix(".part")
            with urllib.request.urlopen(f"{REPO}/resolve/{REV}/{name}", timeout=90) as r, temp.open("wb") as f:
                shutil.copyfileobj(r, f)
            if hashlib.sha256(temp.read_bytes()).hexdigest() != digest:
                raise ValueError(f"Bad download for {name}")
            temp.replace(path)
        if not path.exists() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Missing or incorrect {path}. Use --download for missing files.")


def pack():
    # Section order matches tm_local_mt.cpp. Share encoder, decoder and
    # language head weights. Only large matrices are quantized per output row.
    data = bytearray()

    def floats(x):
        data.extend(x.astype("<f4", copy=False).tobytes())

    def matrix(w):
        scales = np.maximum(np.max(np.abs(w), axis=1), np.float32(1e-9)) / np.float32(127)
        floats(scales)
        data.extend(np.rint(w / scales[:, None]).clip(-127, 127).astype("i1").tobytes())

    vocab = json.loads((SOURCE / "vocab.json").read_text(encoding="utf8"))
    tokenizer = sp.SentencePieceProcessor(model_file=str(SOURCE / "source.spm"))
    scores = {tokenizer.id_to_piece(i): tokenizer.get_score(i) for i in range(3, len(tokenizer))}
    assert len(vocab) == 53685 and vocab[">>vie<<"] == 3 and vocab["<pad>"] == 53684
    for piece in sorted(vocab, key=vocab.get):
        raw = piece.encode()
        data.extend(struct.pack("<fB", scores.get(piece, 0), len(raw)))
        data.extend(raw)
    data.extend(bytes(-len(data) % 4))

    for side in ("encoder", "decoder"):
        graph = onnx.load(SOURCE / f"{side}_model.onnx", load_external_data=False).graph
        tensors = {x.name: onnx.numpy_helper.to_array(x) for x in graph.initializer}
        weights = {n.name: tensors[n.input[1]].T for n in graph.node
                   if n.op_type == "MatMul" and n.input[1] in tensors}
        prefix = "model.decoder." if side == "decoder" else ""
        path = "/model/decoder/" if prefix else "/"
        if not prefix:
            shared = tensors["embed_tokens.weight"]
            matrix(shared)
        else:
            assert np.array_equal(shared, tensors["model.shared.weight"])
            floats(tensors["final_logits_bias"])
        floats(tensors[prefix + "embed_positions.weight"][:96])
        for layer in range(6):
            base = f"layers.{layer}"

            def linear(name):
                matrix(weights[f"{path}{base}/{name.replace('.', '/')}/MatMul"])
                floats(tensors[f"{prefix}{base}.{name}.bias"])

            def norm(name):
                for kind in ("weight", "bias"):
                    floats(tensors[f"{prefix}{base}.{name}.{kind}"])

            for block in (["self_attn", "encoder_attn"] if prefix else ["self_attn"]):
                for proj in ("q", "k", "v", "out"):
                    linear(f"{block}.{proj}_proj")
                norm(block + "_layer_norm")
            linear("fc1")
            linear("fc2")
            norm("final_layer_norm")

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    tmp = OUTPUT.with_suffix(".tmp")
    with tmp.open("wb") as f:
        f.write(struct.pack("<8sII", b"TMOPUS01", len(data), zlib.crc32(data)))
        f.write(data)
    tmp.replace(OUTPUT)
    print(f"{OUTPUT} ({len(data) + 16:,} bytes)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--download", action="store_true")
    check_files(parser.parse_args().download)
    pack()
