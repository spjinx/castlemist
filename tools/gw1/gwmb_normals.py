"""Tangent-space normal maps generated from GW1 colour (GW1's old models and terrain have none).

height = linear luminance, minus a Gaussian blur of it (a high-pass, so large light / dark patches do
not become slopes), Sobel gradients x strength; Unity / OpenGL convention: +X right (u), +Y up the
image (green up: the image's top row is Unity's v = 1 after the glTF / FBX import flips v)."""
import numpy as np


def srgb_to_linear(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def _box(a, r, axis, mode):
    if r < 1:
        return a
    pad = [(0, 0)] * a.ndim
    pad[axis] = (r + 1, r)
    p = np.pad(a, pad, mode=mode)
    c = np.cumsum(p, axis=axis, dtype=np.float64)
    n = a.shape[axis]
    hi = np.take(c, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis)
    lo = np.take(c, np.arange(0, n), axis=axis)
    return (hi - lo) / (2 * r + 1)


def gaussian(a, sigma, wrap=True):
    """Approximate Gaussian blur (three box passes per axis), edges wrapped or reflected."""
    mode = "wrap" if wrap else "reflect"
    r = max(1, int(round(np.sqrt(12.0 * sigma * sigma / 3.0 + 1.0) / 2.0)))
    for _ in range(3):
        a = _box(a, r, 0, mode)
        a = _box(a, r, 1, mode)
    return a


def normal_map(rgb, strength, sigma, wrap=True):
    """rgb: float sRGB 0..1 [h, w, 3+]. Returns float RGB 0..1 [h, w, 3] (encoded normal)."""
    lin = srgb_to_linear(np.clip(rgb[..., :3], 0, 1))
    h = 0.2126 * lin[..., 0] + 0.7152 * lin[..., 1] + 0.0722 * lin[..., 2]
    h = h - gaussian(h, sigma, wrap)
    mode = "wrap" if wrap else "reflect"
    p = np.pad(h, 1, mode=mode)
    gx = ((p[:-2, 2:] + 2 * p[1:-1, 2:] + p[2:, 2:]) - (p[:-2, :-2] + 2 * p[1:-1, :-2] + p[2:, :-2]))
    gr = ((p[2:, :-2] + 2 * p[2:, 1:-1] + p[2:, 2:]) - (p[:-2, :-2] + 2 * p[:-2, 1:-1] + p[:-2, 2:]))  # d/d(row), row down
    n = np.stack([-gx * strength, gr * strength, np.ones_like(h)], -1)   # dh/dv = -dh/drow -> ny = +gr
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5
