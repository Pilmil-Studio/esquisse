#!/usr/bin/env python3
"""Génère des fixtures PSD synthétiques à la volée pour les tests d'import."""

import os
import struct
import sys


def packbits_encode(row: bytes) -> bytes:
    """Encode une ligne selon PackBits (RLE PSD)."""
    out = bytearray()
    n = len(row)
    i = 0
    while i < n:
        # Cherche une répétition d'au moins 2 octets identiques
        run_len = 1
        while i + run_len < n and run_len < 128 and row[i + run_len] == row[i]:
            run_len += 1
        if run_len >= 2:
            out.append((257 - run_len) & 0xFF)
            out.append(row[i])
            i += run_len
        else:
            lit_start = i
            lit_len = 0
            while i < n and lit_len < 128:
                if i + 1 < n and row[i] == row[i + 1]:
                    break
                i += 1
                lit_len += 1
            out.append((lit_len - 1) & 0xFF)
            out.extend(row[lit_start:lit_start + lit_len])
    return bytes(out)


def encode_rle_channel(plane: bytes, width: int, height: int) -> bytes:
    rows = []
    counts = bytearray()
    for y in range(height):
        comp = packbits_encode(plane[y * width:(y + 1) * width])
        counts.extend(struct.pack(">H", len(comp)))
        rows.append(comp)
    return struct.pack(">H", 1) + bytes(counts) + b"".join(rows)


def encode_raw_channel(plane: bytes) -> bytes:
    return struct.pack(">H", 0) + plane


def make_pascal_name(name: str) -> bytes:
    raw = name.encode("ascii")[:255]
    buf = bytes([len(raw)]) + raw
    pad = (4 - (len(buf) % 4)) % 4
    return buf + b"\x00" * pad


def make_mask_data(top: int, left: int, bottom: int, right: int, default: int, flags: int) -> bytes:
    """Section « layer mask data » de 20 octets (hors longueur)."""
    return struct.pack(">iiiiBBH", top, left, bottom, right, default, flags, 0)


def make_record(name: str, rect: tuple, channels: list, blend: bytes = b"norm",
                opacity: int = 255, flags: int = 0, mask: bytes = b"",
                section: int = 0, section_key: bytes = b"") -> bytes:
    """Enregistrement de calque ; `section` non nul ajoute un bloc lsct."""
    top, left, bottom, right = rect
    rec = bytearray(struct.pack(">iiiiH", top, left, bottom, right, len(channels)))
    for cid, cdata in channels:
        rec.extend(struct.pack(">hI", cid, len(cdata)))
    extra = bytearray(struct.pack(">I", len(mask)) + mask + struct.pack(">I", 0))
    extra.extend(make_pascal_name(name))
    if section:
        data = struct.pack(">I", section)
        if section_key:
            data += b"8BIM" + section_key
        extra.extend(b"8BIMlsct" + struct.pack(">I", len(data)) + data)
    rec.extend(struct.pack(">4s4sBBBBI", b"8BIM", blend, opacity, 0, flags, 0, len(extra)))
    rec.extend(extra)
    return bytes(rec)


def build_groups_masks_psd(path: str) -> None:
    """Groupes sur 3 niveaux avec masques : ordre bas -> haut, marqueur 3, enfants, en-tête."""
    width, height = 16, 12
    empty = [(cid, struct.pack(">H", 0)) for cid in (-1, 0, 1, 2)]
    pixels = [(cid, encode_raw_channel(bytes([200] * 16))) for cid in (-1, 0, 1, 2)]

    # Feuille 4x4 en (top 1, left 2) : masque relatif (bit 0) et inversé (bit 2), plus un canal -3.
    leaf_mask = make_mask_data(1, 2, 3, 4, 0, 0x01 | 0x04)
    leaf_chans = pixels + [(-2, encode_raw_channel(bytes([10] * 4))), (-3, struct.pack(">H", 0))]
    # Groupe G2 : masque absolu désactivé (bit 1).
    g2_mask = make_mask_data(0, 0, 4, 4, 0, 0x02)
    g2_chans = empty + [(-2, encode_rle_channel(bytes([180] * 16), 4, 4))]

    end = ((0, 0, 0, 0), empty)
    layers = [
        (make_record("</Layer group>", *end, section=3), empty),
        (make_record("</Layer group>", *end, section=3), empty),
        (make_record("</Layer group>", *end, section=3), empty),
        (make_record("Feuille", (1, 2, 5, 6), leaf_chans, blend=b"lddg", mask=leaf_mask), leaf_chans),
        (make_record("G3", (0, 0, 0, 0), empty, section=1), empty),
        (make_record("G2", (0, 0, 0, 0), g2_chans, mask=g2_mask, section=2,
                     section_key=b"mul "), g2_chans),
        (make_record("G1", (0, 0, 0, 0), empty, section=1, section_key=b"pass"), empty),
    ]

    blob = bytearray()
    for record, _ in layers:
        blob.extend(record)
    for _, chans in layers:
        for _, cdata in chans:
            blob.extend(cdata)
    layer_info = struct.pack(">h", len(layers)) + bytes(blob)
    if len(layer_info) % 2 == 1:
        layer_info += b"\x00"
    section = struct.pack(">I", len(layer_info)) + layer_info

    with open(path, "wb") as f:
        f.write(struct.pack(">4sH6sHIIHH", b"8BPS", 1, b"\x00" * 6, 3, height, width, 8, 3))
        f.write(struct.pack(">II", 0, 0))
        f.write(struct.pack(">I", len(section)))
        f.write(section)
        f.write(struct.pack(">H", 0) + bytes(width * height * 3))


def build_two_layer_psd(path: str) -> None:
    width, height = 64, 48

    # Calque 0 (bas) : 64x48 opaque bleu-vert (20, 140, 180, 255), données brutes, Normal 100%
    n0 = width * height
    l0_r = bytes([20] * n0)
    l0_g = bytes([140] * n0)
    l0_b = bytes([180] * n0)
    l0_a = bytes([255] * n0)
    l0_chans = [
        (-1, encode_raw_channel(l0_a)),
        (0, encode_raw_channel(l0_r)),
        (1, encode_raw_channel(l0_g)),
        (2, encode_raw_channel(l0_b)),
    ]

    # Calque 1 (haut) : décalé (10, 8) -> (42, 40), taille 32x32, RLE PackBits,
    # rouge (200, 60, 40, 255), Multiply à ~50% (128/255), avec un masque utilisateur blanc
    lw, lh = 32, 32
    n1 = lw * lh
    l1_r = bytes([200] * n1)
    l1_g = bytes([60] * n1)
    l1_b = bytes([40] * n1)
    l1_a = bytes([255] * n1)
    l1_mask = encode_raw_channel(bytes([255] * n1))
    l1_chans = [
        (-2, l1_mask),
        (-1, encode_rle_channel(l1_a, lw, lh)),
        (0, encode_rle_channel(l1_r, lw, lh)),
        (1, encode_rle_channel(l1_g, lw, lh)),
        (2, encode_rle_channel(l1_b, lw, lh)),
    ]

    # Enregistrements de calques
    records = bytearray()
    # Calque 0
    records.extend(struct.pack(">iiiiH", 0, 0, height, width, len(l0_chans)))
    for cid, cdata in l0_chans:
        records.extend(struct.pack(">hI", cid, len(cdata)))
    extra0 = struct.pack(">II", 0, 0) + make_pascal_name("Fond")
    records.extend(struct.pack(">4s4sBBBBI", b"8BIM", b"norm", 255, 0, 0, 0, len(extra0)))
    records.extend(extra0)

    # Calque 1
    records.extend(struct.pack(">iiiiH", 8, 10, 40, 42, len(l1_chans)))
    for cid, cdata in l1_chans:
        records.extend(struct.pack(">hI", cid, len(cdata)))
    mask_extra = make_mask_data(8, 10, 40, 42, 255, 0)
    extra1 = struct.pack(">I", len(mask_extra)) + mask_extra + struct.pack(">I", 0) + make_pascal_name("Ombre RLE")
    records.extend(struct.pack(">4s4sBBBBI", b"8BIM", b"mul ", 128, 0, 0, 0, len(extra1)))
    records.extend(extra1)

    channel_blob = bytearray()
    for _, cdata in l0_chans:
        channel_blob.extend(cdata)
    for _, cdata in l1_chans:
        channel_blob.extend(cdata)

    layer_info = struct.pack(">h", 2) + bytes(records) + bytes(channel_blob)
    if len(layer_info) % 2 == 1:
        layer_info += b"\x00"
    layer_section = struct.pack(">I", len(layer_info)) + layer_info

    # Image composite minimale (raw, 4 canaux)
    comp_plane = bytes([0] * (width * height))
    image_data = struct.pack(">H", 0) + comp_plane * 4

    with open(path, "wb") as f:
        # En-tête 8BPS v1, 4 canaux, 8 bits, RGB(3)
        f.write(struct.pack(">4sH6sHIIHH", b"8BPS", 1, b"\x00" * 6, 4, height, width, 8, 3))
        f.write(struct.pack(">I", 0))  # Color Mode Data
        f.write(struct.pack(">I", 0))  # Image Resources
        f.write(struct.pack(">I", len(layer_section)))
        f.write(layer_section)
        f.write(image_data)


def build_composite_only_psd(path: str) -> None:
    width, height = 16, 12
    n = width * height
    r = bytes([100] * n)
    g = bytes([150] * n)
    b = bytes([200] * n)
    a = bytes([255] * n)
    with open(path, "wb") as f:
        f.write(struct.pack(">4sH6sHIIHH", b"8BPS", 1, b"\x00" * 6, 4, height, width, 8, 3))
        f.write(struct.pack(">I", 0))
        f.write(struct.pack(">I", 0))
        f.write(struct.pack(">I", 0))  # Aucun calque
        f.write(struct.pack(">H", 0) + r + g + b + a)


def build_unsupported_psd(path: str, depth: int, color_mode: int) -> None:
    with open(path, "wb") as f:
        f.write(struct.pack(">4sH6sHIIHH", b"8BPS", 1, b"\x00" * 6, 4, 8, 8, depth, color_mode))
        f.write(struct.pack(">III", 0, 0, 0))
        f.write(struct.pack(">H", 0))


def main() -> int:
    if len(sys.argv) != 2:
        print("Usage: make_psd_fixture.py <output_dir>", file=sys.stderr)
        return 2
    out_dir = sys.argv[1]
    os.makedirs(out_dir, exist_ok=True)
    build_two_layer_psd(os.path.join(out_dir, "two_layers.psd"))
    build_groups_masks_psd(os.path.join(out_dir, "groups_masks.psd"))
    build_composite_only_psd(os.path.join(out_dir, "composite_only.psd"))
    build_unsupported_psd(os.path.join(out_dir, "16bit.psd"), 16, 3)
    build_unsupported_psd(os.path.join(out_dir, "32bit.psd"), 32, 3)
    build_unsupported_psd(os.path.join(out_dir, "cmyk.psd"), 8, 4)
    build_unsupported_psd(os.path.join(out_dir, "lab.psd"), 8, 9)
    return 0


if __name__ == "__main__":
    sys.exit(main())
