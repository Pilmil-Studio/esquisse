#!/usr/bin/env python3
"""Vérification externe des fichiers PNG, JPEG, OpenRaster et PSD produits par Esquisse."""

import sys
import xml.etree.ElementTree as ET
import zipfile
from PIL import Image


def verify_png(path: str) -> None:
    with Image.open(path) as im:
        assert im.format == "PNG", f"Format inattendu: {im.format}"
        assert im.size == (300, 270), f"Dimensions PNG inattendues: {im.size}"
        rgba = im.convert("RGBA")
        # Fond transparent en (0, 0)
        assert rgba.getpixel((0, 0)) == (0, 0, 0, 0), f"Pixel (0,0)={rgba.getpixel((0,0))}"
        # Carré rouge opaque en (40, 40)
        p_red = rgba.getpixel((40, 40))
        assert p_red == (220, 40, 30, 255), f"Pixel rouge={p_red}"
        # Carré bleu semi-transparent (alpha ~128) en (150, 150)
        p_blue = rgba.getpixel((150, 150))
        assert abs(p_blue[0] - 20) <= 2 and abs(p_blue[2] - 220) <= 2 and abs(p_blue[3] - 128) <= 1, (
            f"Pixel semi-transparent={p_blue}"
        )


def verify_jpeg(path: str) -> None:
    with Image.open(path) as im:
        assert im.format == "JPEG", f"Format inattendu: {im.format}"
        assert im.size == (300, 270), f"Dimensions JPEG inattendues: {im.size}"
        rgb = im.convert("RGB")
        # Fond papier #F7F4EE (247, 244, 238) en (10, 10)
        p_bg = rgb.getpixel((10, 10))
        err_bg = sum(abs(a - b) for a, b in zip(p_bg, (247, 244, 238))) / 3.0
        assert err_bg < 4.0, f"Écart fond papier trop élevé: {p_bg} (err={err_bg})"
        # Zone rouge en (40, 40)
        p_red = rgb.getpixel((40, 40))
        err_red = sum(abs(a - b) for a, b in zip(p_red, (220, 40, 30))) / 3.0
        assert err_red < 8.0, f"Écart carré rouge trop élevé: {p_red} (err={err_red})"


def verify_ora(path: str) -> None:
    with zipfile.ZipFile(path, "r") as zf:
        infos = zf.infolist()
        assert infos, "Archive ORA vide"
        assert infos[0].filename == "mimetype", f"Premier fichier != mimetype: {infos[0].filename}"
        assert infos[0].compress_type == zipfile.ZIP_STORED, "mimetype doit être non compressé"
        assert zf.read("mimetype") == b"image/openraster", "Contenu mimetype invalide"

        root = ET.fromstring(zf.read("stack.xml"))
        assert root.tag == "image"
        assert root.attrib["w"] == "320" and root.attrib["h"] == "280"
        stack = root.find("stack")
        assert stack is not None
        layers = stack.findall("layer")
        assert len(layers) == 2

        with zf.open("mergedimage.png") as f:
            with Image.open(f) as merged:
                assert merged.size == (320, 280)
                rgba = merged.convert("RGBA")
                # Vérifie la zone où Multiply recouvre le fond
                p = rgba.getpixel((60, 60))
                assert p[3] == 255, f"Alpha mergedimage inattendu: {p}"

        with zf.open("Thumbnails/thumbnail.png") as f:
            with Image.open(f) as thumb:
                assert max(thumb.size) <= 256, f"Miniature trop grande: {thumb.size}"
                assert thumb.size == (256, 224), f"Ratio miniature inattendu: {thumb.size}"


def verify_psd(path: str) -> None:
    # PSD avec groupe et masque : structure lisible et image composite intacte.
    with Image.open(path) as im:
        assert im.format == "PSD", f"Format inattendu: {im.format}"
        assert im.size == (64, 48), f"Dimensions PSD inattendues: {im.size}"
        im.load()
        assert im.convert("RGB").getpixel((3, 3)) == (222, 222, 222), "Composite PSD inattendu"


def main() -> int:
    if len(sys.argv) not in (4, 5):
        print("Usage: verify_with_pillow.py <png> <jpg> <ora> [psd]", file=sys.stderr)
        return 2
    verify_png(sys.argv[1])
    verify_jpeg(sys.argv[2])
    verify_ora(sys.argv[3])
    if len(sys.argv) == 5:
        verify_psd(sys.argv[4])
    return 0


if __name__ == "__main__":
    sys.exit(main())
