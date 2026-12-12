#!/usr/bin/env python3
"""Builds MaterialShowcase.glb: a small glTF 2.0 scene that exercises every
part of Lapis' material system (and doubles as a demo asset).

  * Brick wall   - base color (JPEG), normal map, occlusion/roughness/metallic (PNG)
  * Metal ball   - metallic 1, brushed roughness map
  * Glow panel   - emissive map (KHR_materials_emissive_strength)
  * Leaf card    - alphaMode MASK, double sided (cut-out foliage)
  * Glass pane   - alphaMode BLEND, double sided (translucent)
  * Toy blocks   - three flat colors that share one material slot

Requires numpy + Pillow. Usage:
  python3 Tools/Generators/make_material_showcase.py [output.glb]
"""
import io
import json
import math
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

RNG = np.random.default_rng(42)


# ----------------------------------------------------------------------------
# textures
# ----------------------------------------------------------------------------
def encode(img, fmt, **kw):
    b = io.BytesIO()
    img.save(b, fmt, **kw)
    return b.getvalue()


def normal_map(height, strength):
    """Tangent-space normal map (+Y up = toward the top of the image, glTF)."""
    gx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5
    gy_down = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5
    n = np.stack([-gx * strength, gy_down * strength, np.ones_like(height)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return Image.fromarray(((n * 0.5 + 0.5) * 255 + 0.5).astype(np.uint8), 'RGB')


def bricks(size=512):
    h, w = size, size
    bh, bw, mortar = size // 8, size // 4, max(3, size // 96)
    y, x = np.mgrid[0:h, 0:w]
    row = y // bh
    xo = (x + (row % 2) * (bw // 2)) % w
    col = xo // bw
    ly, lx = y % bh, xo % bw
    # distance to the brick's edge -> beveled height
    edge = np.minimum(np.minimum(ly, bh - 1 - ly), np.minimum(lx, bw - 1 - lx)).astype(np.float32)
    height = np.clip((edge - mortar) / 4.0, 0.0, 1.0)
    noise = RNG.normal(0, 1, (h, w)).astype(np.float32)
    noise = np.array(Image.fromarray(((noise * 20 + 128).clip(0, 255)).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.2)),
                     np.float32) / 255.0 - 0.5
    height = height * (0.85 + 0.3 * noise)
    # per-brick tint
    tint = RNG.uniform(0.75, 1.15, (h // bh + 2, w // bw + 2))
    t = tint[row, col]
    brick = np.stack([0.62 * t, 0.28 * t, 0.20 * t], -1) * (0.9 + 0.35 * noise[..., None])
    mortar_c = np.array([0.72, 0.70, 0.66])[None, None, :] * (0.9 + 0.2 * noise[..., None])
    is_brick = (height > 0.02)[..., None]
    base = np.where(is_brick, brick, mortar_c)
    base_img = Image.fromarray((base.clip(0, 1) * 255).astype(np.uint8), 'RGB')
    occlusion = np.where(height > 0.02, 1.0, 0.55) * (0.92 + 0.08 * height)
    rough = np.where(height > 0.02, 0.82 + 0.25 * noise, 0.95)
    orm = np.stack([occlusion, rough, np.zeros_like(rough)], -1)
    orm_img = Image.fromarray((orm.clip(0, 1) * 255).astype(np.uint8), 'RGB')
    return base_img, normal_map(height, 6.0), orm_img


def brushed(size=256):
    streak = RNG.normal(0, 1, (size, 1)).repeat(size, 1) * 0.6 + RNG.normal(0, 1, (size, size)) * 0.15
    streak = np.array(Image.fromarray(((streak * 30 + 128).clip(0, 255)).astype(np.uint8)).filter(ImageFilter.BoxBlur(1)),
                      np.float32) / 255.0
    rough = 0.22 + 0.25 * streak
    orm = np.stack([np.ones_like(rough), rough, np.ones_like(rough)], -1)
    return Image.fromarray((orm.clip(0, 1) * 255).astype(np.uint8), 'RGB')


def glow(size=256):
    img = Image.new('RGB', (size, size), (6, 8, 12))
    d = ImageDraw.Draw(img)
    for i in range(1, 8):
        r = i * size // 16
        d.ellipse([size // 2 - r, size // 2 - r, size // 2 + r, size // 2 + r], outline=(40, 200, 255) if i % 2 else (255, 120, 40),
                  width=max(2, size // 64))
    d.rectangle([0, 0, size - 1, size - 1], outline=(40, 200, 255), width=size // 32)
    return img.filter(ImageFilter.GaussianBlur(0.8))


def leaves(size=256):
    img = Image.new('RGBA', (size, size), (40, 90, 30, 0))
    d = ImageDraw.Draw(img)
    for _ in range(26):
        cx, cy = RNG.uniform(0.15, 0.85, 2) * size
        lw, lh = RNG.uniform(0.06, 0.11) * size, RNG.uniform(0.16, 0.26) * size
        g = int(RNG.uniform(110, 190))
        leaf = Image.new('RGBA', (int(lw * 2), int(lh * 2)), (0, 0, 0, 0))
        ImageDraw.Draw(leaf).ellipse([0, 0, int(lw * 2) - 1, int(lh * 2) - 1], fill=(int(g * 0.45), g, int(g * 0.3), 255))
        ImageDraw.Draw(leaf).line([int(lw), 2, int(lw), int(lh * 2) - 2], fill=(30, 70, 20, 255), width=2)
        leaf = leaf.rotate(RNG.uniform(0, 360), expand=True, resample=Image.BICUBIC)
        img.alpha_composite(leaf, (int(cx - leaf.width / 2) % size, int(cy - leaf.height / 2) % size))
    return img


# ----------------------------------------------------------------------------
# geometry
# ----------------------------------------------------------------------------
def box(sx, sy, sz, uv_scale=(1.0, 1.0)):
    faces = [((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
             ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0))]
    half = np.array([sx, sy, sz]) * 0.5
    P, N, T, I = [], [], [], []
    for n, u, v in faces:
        n, u, v = map(np.array, (n, u, v))
        base = len(P)
        su = abs(np.dot(u, [sx, sy, sz])) * uv_scale[0]
        sv = abs(np.dot(v, [sx, sy, sz])) * uv_scale[1]
        for (a, b) in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
            P.append((n + u * a + v * b) * half)
            N.append(n)
            T.append(((a + 1) * 0.5 * su, (1 - (b + 1) * 0.5) * sv))   # glTF: v grows downward
        I += [base, base + 1, base + 2, base, base + 2, base + 3]
    return np.array(P, np.float32), np.array(N, np.float32), np.array(T, np.float32), np.array(I, np.uint32)


def sphere(r, seg=48, rings=24):
    P, N, T, I = [], [], [], []
    for j in range(rings + 1):
        th = math.pi * j / rings
        for i in range(seg + 1):
            ph = 2 * math.pi * i / seg
            n = (math.sin(th) * math.cos(ph), math.cos(th), math.sin(th) * math.sin(ph))
            P.append(np.array(n) * r)
            N.append(n)
            T.append((i / seg * 2, j / rings))
    for j in range(rings):
        for i in range(seg):
            a, b = j * (seg + 1) + i, (j + 1) * (seg + 1) + i
            I += [a, a + 1, b, a + 1, b + 1, b]
    return np.array(P, np.float32), np.array(N, np.float32), np.array(T, np.float32), np.array(I, np.uint32)


def quad(w, h):
    P = np.array([(-w / 2, 0, 0), (w / 2, 0, 0), (w / 2, h, 0), (-w / 2, h, 0)], np.float32)
    N = np.array([(0, 0, 1)] * 4, np.float32)
    T = np.array([(0, 1), (1, 1), (1, 0), (0, 0)], np.float32)
    return P, N, T, np.array([0, 1, 2, 0, 2, 3], np.uint32)


# ----------------------------------------------------------------------------
# glTF writer
# ----------------------------------------------------------------------------
class Gltf:
    def __init__(self):
        self.bin = bytearray()
        self.doc = {'asset': {'version': '2.0', 'generator': 'Lapis make_material_showcase.py'},
                    'scene': 0, 'scenes': [{'nodes': []}], 'nodes': [], 'meshes': [], 'materials': [],
                    'textures': [], 'images': [], 'samplers': [{'wrapS': 10497, 'wrapT': 10497}],
                    'accessors': [], 'bufferViews': [], 'buffers': [],
                    'extensionsUsed': ['KHR_materials_emissive_strength']}

    def view(self, data, target=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        v = {'buffer': 0, 'byteOffset': len(self.bin), 'byteLength': len(data)}
        if target:
            v['target'] = target
        self.bin += data
        self.doc['bufferViews'].append(v)
        return len(self.doc['bufferViews']) - 1

    def accessor(self, arr, kind, target):
        comp = 5126 if arr.dtype == np.float32 else 5125
        a = {'bufferView': self.view(arr.tobytes(), target), 'componentType': comp, 'count': len(arr), 'type': kind}
        if kind == 'VEC3':
            a['min'] = arr.min(0).tolist()
            a['max'] = arr.max(0).tolist()
        self.doc['accessors'].append(a)
        return len(self.doc['accessors']) - 1

    def texture(self, data, mime):
        self.doc['images'].append({'bufferView': self.view(data), 'mimeType': mime})
        self.doc['textures'].append({'source': len(self.doc['images']) - 1, 'sampler': 0})
        return len(self.doc['textures']) - 1

    def material(self, m):
        self.doc['materials'].append(m)
        return len(self.doc['materials']) - 1

    def mesh(self, name, prims):
        out = []
        for (P, N, T, I), mat in prims:
            out.append({'attributes': {'POSITION': self.accessor(P, 'VEC3', 34962), 'NORMAL': self.accessor(N, 'VEC3', 34962),
                                       'TEXCOORD_0': self.accessor(T, 'VEC2', 34962)},
                        'indices': self.accessor(I, 'SCALAR', 34963), 'material': mat})
        self.doc['meshes'].append({'name': name, 'primitives': out})
        return len(self.doc['meshes']) - 1

    def node(self, name, mesh, t, r=None):
        n = {'name': name, 'mesh': mesh, 'translation': list(map(float, t))}
        if r:
            n['rotation'] = r
        self.doc['nodes'].append(n)
        self.doc['scenes'][0]['nodes'].append(len(self.doc['nodes']) - 1)

    def glb(self):
        while len(self.bin) % 4:
            self.bin.append(0)
        self.doc['buffers'] = [{'byteLength': len(self.bin)}]
        js = json.dumps(self.doc, separators=(',', ':')).encode()
        js += b' ' * ((4 - len(js) % 4) % 4)
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        return (struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(js), 0x4E4F534A) + js +
                struct.pack('<II', len(self.bin), 0x004E4942) + bytes(self.bin))


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'MaterialShowcase.glb'
    g = Gltf()
    base, normal, orm = bricks(512)
    t_base = g.texture(encode(base, 'JPEG', quality=88), 'image/jpeg')
    t_norm = g.texture(encode(normal, 'PNG'), 'image/png')
    t_orm = g.texture(encode(orm, 'PNG'), 'image/png')
    t_metal = g.texture(encode(brushed(256), 'PNG'), 'image/png')
    t_glow = g.texture(encode(glow(256), 'PNG'), 'image/png')
    t_leaf = g.texture(encode(leaves(256), 'PNG'), 'image/png')

    m_brick = g.material({'name': 'Brick', 'pbrMetallicRoughness': {'baseColorTexture': {'index': t_base},
                          'metallicRoughnessTexture': {'index': t_orm}, 'metallicFactor': 0.0},
                          'normalTexture': {'index': t_norm, 'scale': 1.0}, 'occlusionTexture': {'index': t_orm}})
    m_metal = g.material({'name': 'BrushedSteel', 'pbrMetallicRoughness': {'baseColorFactor': [0.92, 0.92, 0.95, 1],
                          'metallicRoughnessTexture': {'index': t_metal}}})
    m_glow = g.material({'name': 'GlowPanel', 'pbrMetallicRoughness': {'baseColorFactor': [0.05, 0.05, 0.05, 1], 'metallicFactor': 0.0,
                         'roughnessFactor': 0.4}, 'emissiveTexture': {'index': t_glow}, 'emissiveFactor': [1, 1, 1],
                         'extensions': {'KHR_materials_emissive_strength': {'emissiveStrength': 4.0}}})
    m_leaf = g.material({'name': 'Leaves', 'pbrMetallicRoughness': {'baseColorTexture': {'index': t_leaf}, 'metallicFactor': 0.0,
                         'roughnessFactor': 0.7}, 'alphaMode': 'MASK', 'alphaCutoff': 0.5, 'doubleSided': True})
    m_glass = g.material({'name': 'Glass', 'pbrMetallicRoughness': {'baseColorFactor': [0.55, 0.8, 1.0, 0.3], 'metallicFactor': 0.0,
                          'roughnessFactor': 0.05}, 'alphaMode': 'BLEND', 'doubleSided': True})
    toy = [g.material({'name': n, 'pbrMetallicRoughness': {'baseColorFactor': c, 'metallicFactor': 0.0, 'roughnessFactor': 0.45}})
           for n, c in [('ToyRed', [0.8, 0.05, 0.04, 1]), ('ToyGreen', [0.1, 0.6, 0.08, 1]), ('ToyBlue', [0.05, 0.2, 0.85, 1])]]

    g.node('BrickWall', g.mesh('BrickWall', [(box(2.4, 1.6, 0.4, (0.5, 0.5)), m_brick)]), (-4.2, 0.8, 0))
    g.node('MetalBall', g.mesh('MetalBall', [(sphere(0.7), m_metal)]), (-1.4, 0.7, 0))
    g.node('GlowPanel', g.mesh('GlowPanel', [(box(1.4, 1.4, 0.1, (1 / 1.4, 1 / 1.4)), m_glow)]), (0.6, 0.8, 0))
    g.node('LeafCard', g.mesh('LeafCard', [(quad(1.4, 1.4), m_leaf)]), (2.4, 0.0, 0))
    g.node('LeafCard2', g.mesh('LeafCard2', [(quad(1.4, 1.4), m_leaf)]), (2.4, 0.0, 0), [0, 0.7071068, 0, 0.7071068])
    g.node('GlassPane', g.mesh('GlassPane', [(quad(1.3, 1.6), m_glass)]), (4.2, 0.0, 0.3))
    blocks = []
    for k, mat in enumerate(toy):
        P, N, T, I = box(0.45, 0.45, 0.45)
        blocks.append(((P + np.array([0, 0.225 + 0.45 * k, 0], np.float32), N, T, I), mat))
    g.node('ToyBlocks', g.mesh('ToyBlocks', blocks), (4.2, 0.0, -1.0))
    data = g.glb()
    open(out, 'wb').write(data)
    print(f'{out}: {len(data) / 1024:.0f} KB, {len(g.doc["materials"])} materials, {len(g.doc["images"])} images')


if __name__ == '__main__':
    main()
