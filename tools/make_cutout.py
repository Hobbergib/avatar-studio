#!/usr/bin/env python3
"""Packs the network that tells a picture's subject from its background.

U-2-Net (small version) by Xuebin Qin and others, Apache License 2.0,
https://github.com/xuebinqin/U-2-Net. The ONNX file is the one published with
https://github.com/danielgatis/rembg (u2netp.onnx).

    pip install numpy onnx onnxruntime
    python3 tools/make_cutout.py u2netp.onnx assets/cutout.bin [tests/answers/cutout.bin]

Out: "CUT1", how many numbers follow, then every convolution's weights
[out][in][3][3] and biases [out] as floats, in the order they are used. (Half
floats would do for most pictures, but visibly shift the unclear ones.)
The structure itself is written out in src/core/subject_net.cpp.
The optional third file is the official runtime's answer to a drawn picture;
tests/cutout_test.cpp draws the same one.
"""
import hashlib
import struct
import sys

import numpy as np
import onnx
from onnx import numpy_helper

KNOWN = "309c8469258dda742793dce0ebea8e6dd393174f89934733ecc8b14c76f4ddd8"


def pack(source, target):
    data = open(source, "rb").read()
    if hashlib.sha256(data).hexdigest() != KNOWN:
        sys.exit("This isn't the u2netp.onnx that src/core/subject_net.cpp was written for.")
    graph = onnx.load_from_string(data).graph
    weights = {i.name: numpy_helper.to_array(i) for i in graph.initializer}
    parts = []
    for node in graph.node:
        if node.op_type == "Conv":
            parts += [weights[node.input[1]].ravel(), weights[node.input[2]].ravel()]
    numbers = np.concatenate(parts).astype("<f4")
    print(f"{len(parts) // 2} convolutions, {len(numbers)} numbers")
    with open(target, "wb") as f:
        f.write(b"CUT1" + struct.pack("<I", len(numbers)) + numbers.tobytes())


def drawn_picture():
    """A ball in front of stripes, 0..1; the same formula is in the test."""
    y, x = np.mgrid[0:320, 0:320].astype(np.float32)
    ball = (x - 170) ** 2 + (y - 150) ** 2 < 90 ** 2
    light = np.clip(1 - ((x - 140) ** 2 + (y - 115) ** 2) / 30000, 0.15, 1)
    stripes = 0.55 + 0.1 * (np.floor((x + y) / 16) % 2)
    r = np.where(ball, 0.95 * light, stripes)
    g = np.where(ball, 0.35 * light, stripes + 0.1)
    b = np.where(ball, 0.10 * light, stripes + 0.2)
    return np.stack([r, g, b]).astype(np.float32)


def answer(source, target):
    import onnxruntime as ort
    mean = np.array([0.485, 0.456, 0.406], np.float32)[:, None, None]
    spread = np.array([0.229, 0.224, 0.225], np.float32)[:, None, None]
    run = ort.InferenceSession(source, providers=["CPUExecutionProvider"])
    out = run.run(None, {run.get_inputs()[0].name: ((drawn_picture() - mean) / spread)[None]})[0][0, 0]
    out[4::8, 4::8].astype("<f4").tofile(target)
    print(f"answer: {out.min():.3f} to {out.max():.3f}, {np.mean(out > 0.5):.1%} is subject")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    pack(sys.argv[1], sys.argv[2])
    if len(sys.argv) > 3:
        answer(sys.argv[1], sys.argv[3])
