"""Contrôle les textes et les deux séries de captures ajoutées aux fiches Play."""

from pathlib import Path
from struct import unpack

ROOT = Path(__file__).resolve().parents[1] / "fastlane/metadata/android"
LANGUES = "de-DE es-ES id it-IT ja-JP ko-KR nl-NL pl-PL pt-BR uk zh-CN zh-TW".split()
LIMITES = {"title": 30, "short_description": 80, "full_description": 4000}
FORMATS = {"phoneScreenshots": (1080, 1920), "tenInchScreenshots": (1800, 3200)}

for langue in [*LANGUES, "fr-FR", "en-US"]:
    for champ, limite in LIMITES.items():
        fichier = ROOT / langue / f"{champ}.txt"
        texte = fichier.read_text(encoding="utf-8").strip()
        if not texte or len(texte) > limite or (champ != "full_description" and "\n" in texte):
            raise ValueError(f"{fichier} : contenu invalide ({len(texte)} caractères)")

for langue in LANGUES:
    for serie, taille in FORMATS.items():
        nombre = 4 if serie == "tenInchScreenshots" else 3
        for numero in range(1, nombre + 1):
            fichier = ROOT / langue / "images" / serie / f"{numero}.png"
            with fichier.open("rb") as image:
                entete = image.read(26)
            if entete[:8] != b"\x89PNG\r\n\x1a\n" or unpack(">IIBB", entete[16:]) != (*taille, 8, 2):
                raise ValueError(f"{fichier} : PNG RVB {taille} attendu")

print("14 fiches et 84 nouvelles captures conformes aux formats attendus.")
