"""Reads the textures we wrote with an independent decoder (Pillow)."""
import sys, numpy as np
from PIL import Image
for s in (64, 128, 260, 440):
    d = Image.open(f"{sys.argv[1]}/out{s}.dds"); d.load()
    p = Image.open(f"{sys.argv[1]}/out{s}.png").convert("RGBA")
    assert d.size == (s, s) and d.mode == "RGBA", (d.size, d.mode)
    a, b = np.asarray(d).astype(int), np.asarray(p).astype(int)
    m = b[..., 3] == 255
    err = abs(a - b)[m].mean()
    assert err < 4, (s, err)
    print(f"{s}: mean error {err:.2f}")
