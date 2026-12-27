#!/usr/bin/env python3
"""Vérifie le plafond physique à partir d'une annotation vidéo à cadence constante."""

import argparse
import csv
import sys
from collections import defaultdict
from fractions import Fraction
from itertools import product

SCENARIOS = set(product(("doigt", "stylet"), ("simple", "chargee"), ("attaque", "continu")))
PLAFOND_MS = 50


def verifier(fichier, cadence):
    maxima = defaultdict(int)
    champs = {"outil", "toile", "phase", "geste", "pointe"}
    lecteur = csv.DictReader(fichier)
    if not lecteur.fieldnames or not champs.issubset(lecteur.fieldnames):
        raise ValueError("Colonnes attendues : outil,toile,phase,geste,pointe.")
    for ligne in lecteur:
        cas = tuple(ligne[cle] for cle in ("outil", "toile", "phase"))
        if cas not in SCENARIOS:
            raise ValueError(f"Ligne {lecteur.line_num} : scénario inconnu.")
        geste, pointe = int(ligne["geste"]), int(ligne["pointe"])
        if geste < 0 or pointe < geste:
            raise ValueError(f"Ligne {lecteur.line_num} : numéros d’images incohérents.")
        maxima[cas] = max(maxima[cas], pointe - geste)

    manque = SCENARIOS - maxima.keys()
    for cas in sorted(manque):
        print(f"Mesure manquante pour {' / '.join(cas)}.", file=sys.stderr)
    conforme = not manque
    for cas, images in sorted(maxima.items()):
        retard = 1000 * images / cadence
        # Le début de chaque événement est connu à une image près.
        borne = 1000 * (images + 1) / cadence
        valide = borne < PLAFOND_MS
        conforme &= valide
        verdict = "OK" if valide else "plafond non démontré"
        print(f"{' / '.join(cas)} — max {float(retard):.2f} ms, borne {float(borne):.2f} ms, {verdict}")
    return conforme


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=argparse.FileType("r", encoding="utf-8"))
    parser.add_argument("--images-par-seconde", type=Fraction, required=True)
    args = parser.parse_args()
    if args.images_par_seconde <= 0:
        parser.error("La cadence doit être positive.")
    try:
        with args.csv as fichier:
            return 0 if verifier(fichier, args.images_par_seconde) else 1
    except (TypeError, ValueError, csv.Error) as erreur:
        print(erreur, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
