#!/usr/bin/env python3
"""Analyse d'une trace Perfetto de tracé (Esquisse) : régularité de la pointe, cadence des images, coût du thread UI.

Usage : python3 -I scripts/analyse-trait.py <trace.pftrace> [--paquet fr.pilmil.esquisse.mesure]
Dépendance : `pip install perfetto` (Python >= 3.10). Sortie : résumé texte, métrique par métrique, avec le
seuil visé et OK / À REVOIR. Code de sortie 0 dans tous les cas (c'est un constat, pas un test).
"""
import argparse
import bisect
import math
import statistics
import sys

GAP_TRAIT_NS = 150e6  # deux images front espacées de plus : deux traits distincts
GAP_IMAGE_MAX_NS = 400e6  # au-delà, ce n'est plus une cadence de tracé
IMAGE_RATEE_MS = 25.0
DOFRAME_LONG_MS = 8.0
FENETRE_VITESSE = 7  # images par fenêtre pour détecter une vitesse à peu près constante
VITESSE_MIN_PX = 1.0  # avancée moyenne minimale par image pour parler de mouvement
DERIVE_VITESSE_MAX = 0.20  # écart relatif maximal entre fenêtres voisines

# Seuils visés : (libellé, seuil affiché, test).
SEUIL_P90_P10 = 1.4
SEUIL_CADENCE_MED_MS = 17.5
SEUIL_CADENCE_P99_MS = 25.0
SEUIL_RATEES_PCT = 1.0
SEUIL_DOFRAME_PCT = 2.0
SEUIL_RECOMPO_PAR_S = 2.0
SEUIL_COUT_FRONT_MS = 2.0
SEUIL_DERIVE_COUT = 1.5


def pct(valeurs, p):
    """Percentile par rang le plus proche sur une liste déjà triée."""
    return valeurs[min(len(valeurs) - 1, int(len(valeurs) * p))]


def decouper_traits(ts_front):
    """Regroupe les instants d'images front en traits (écart > GAP_TRAIT_NS = nouveau trait)."""
    traits, cur = [], []
    for t in ts_front:
        if cur and t - cur[-1] > GAP_TRAIT_NS:
            traits.append(cur)
            cur = []
        cur.append(t)
    if cur:
        traits.append(cur)
    return traits


def avancees_vitesse_constante(par_trait):
    """Avancées retenues : fenêtres de FENETRE_VITESSE images en mouvement dont la vitesse moyenne ne
    dérive pas de plus de DERIVE_VITESSE_MAX par rapport à la fenêtre précédente. par_trait = [[px, ...], ...]."""
    gardees = []
    for av in par_trait:
        n = FENETRE_VITESSE
        moyennes = [statistics.fmean(av[i:i + n]) for i in range(0, len(av) - n + 1, n)]
        for k in range(1, len(moyennes)):
            m, prec = moyennes[k], moyennes[k - 1]
            if m >= VITESSE_MIN_PX and prec > 0 and abs(m - prec) / m <= DERIVE_VITESSE_MAX:
                gardees.extend(av[k * n:(k + 1) * n])
    return gardees


def verdict(ok):
    return "OK" if ok else "À REVOIR"


def ligne(nom, valeur, seuil, ok):
    return f"  [{verdict(ok):8s}] {nom} : {valeur}  (visé : {seuil})"


def regularite_pointe(points, traits_fenetres):
    par_trait = []
    for debut, fin in traits_fenetres:
        pts = [p for p in points if debut <= p[0] <= fin]
        par_trait.append([math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(pts, pts[1:])])
    gardees = sorted(avancees_vitesse_constante(par_trait))
    if len(gardees) < 20:
        return None, f"données insuffisantes ({len(gardees)} images à vitesse constante ; tracer des lignes régulières)"
    p10, p90 = pct(gardees, 0.10), pct(gardees, 0.90)
    if p10 <= 0:
        return None, "p10 nul"
    rapport = p90 / p10
    return rapport, (
        f"p90/p10 = {rapport:.2f} sur {len(gardees)} images (avancée médiane {statistics.median(gardees):.1f} px, "
        f"p10 {p10:.1f}, p90 {p90:.1f})"
    )


def cadence_front(ts_front, ts_multi, ts_touch):
    """Écarts entre images front pendant que le doigt bouge, hors fenêtres à deux doigts (drawMulti)."""
    ecarts = []
    for a, b in zip(ts_front, ts_front[1:]):
        if b - a >= GAP_IMAGE_MAX_NS:
            continue
        if bisect.bisect_left(ts_multi, b) - bisect.bisect_right(ts_multi, a) > 0:
            continue
        if ts_touch and bisect.bisect_left(ts_touch, b) - bisect.bisect_right(ts_touch, a) < 1:
            continue  # doigt immobile : pas de cadence à juger
        ecarts.append((b - a) / 1e6)
    return sorted(ecarts)


def cout_par_quart(durees_ms):
    n = len(durees_ms)
    q = n // 4
    if q == 0:
        return None
    return [statistics.fmean(durees_ms[i * q:(i + 1) * q if i < 3 else n]) for i in range(4)]


def analyser(tp, paquet):
    def requete(sql):
        return list(tp.query(sql))

    app = f"select utid from thread t join process p using(upid) where p.name like '%{paquet}%'"
    if not requete(f"select 1 as x from ({app}) limit 1"):
        return [f"Aucun processus « {paquet} » dans la trace (option --paquet)."]

    def tranches(motif_sql, extra=""):
        return requete(
            f"select s.ts, s.dur, s.name from slice s join thread_track tt on s.track_id=tt.id "
            f"where tt.utid in ({app}) and ({motif_sql}) {extra} order by s.ts"
        )

    def compteur(nom):
        return [
            (r.ts, r.value)
            for r in requete(
                f"select c.ts, c.value from counter c join counter_track t on c.track_id=t.id "
                f"where t.name like '{nom}%' order by c.ts"
            )
        ]

    delais = sorted(v / 1000 for _, v in compteur("esq.firstTipDelayUs"))
    debut_trait = []
    if delais:
        debut_trait.append(
            f"Toucher → première pointe front : médiane {statistics.median(delais):.1f} ms, "
            f"p95 {pct(delais, 0.95):.1f} ms, maximum {delais[-1]:.1f} ms "
            f"(n={len(delais)})"
        )

    front = tranches("s.name like 'esq.drawFront%'")
    ts_front = [r.ts for r in front]
    multi = [r.ts for r in tranches("s.name like 'esq.drawMulti%'")]
    touch = [r.ts for r in tranches("s.name = 'AndroidOwner:onTouch'")]
    traits = decouper_traits(ts_front)
    traits = [t for t in traits if len(t) >= 2]
    if not traits:
        return debut_trait + ["Aucun trait trouvé (pas de tranche esq.drawFront) : tracer pendant la capture, variante « mesure »."]
    fenetres = [(t[0], t[-1]) for t in traits]
    duree_s = sum((f - d) for d, f in fenetres) / 1e9
    sortie = [
        f"Traits : {len(traits)}, {sum(len(t) for t in traits)} images front, {duree_s:.1f} s de tracé.",
        "",
    ]

    sortie.extend(debut_trait + [""] if debut_trait else [])

    # 1. Régularité de la pointe.
    cx, cy = compteur("esq.tipX"), compteur("esq.tipY")
    sortie.append("Régularité de la pointe (compteurs esq.tipX / esq.tipY, dixièmes de pixel)")
    if len(cx) == len(cy) and len(cx) > 1:
        points = [(a[0], a[1] / 10.0, b[1] / 10.0) for a, b in zip(cx, cy)]
        fin_image = {r.ts: r.ts + max(0, r.dur) for r in front}
        fenetres_pointe = [(debut, fin_image[fin]) for debut, fin in fenetres]
        rapport, texte = regularite_pointe(points, fenetres_pointe)
        if rapport is None:
            sortie.append(f"  [À REVOIR ] {texte}")
        else:
            sortie.append(ligne("avancée par image", texte, f"p90/p10 <= {SEUIL_P90_P10}", rapport <= SEUIL_P90_P10))
    else:
        sortie.append("  [À REVOIR ] compteurs esq.tip* absents : utiliser l'APK de la variante « mesure » ou debug")
    sortie.append("")

    # 2. Cadence et images ratées.
    ecarts = cadence_front(ts_front, multi, touch)
    sortie.append("Cadence des images front (doigt en mouvement, hors gestes à deux doigts)")
    if ecarts:
        med, p99 = statistics.median(ecarts), pct(ecarts, 0.99)
        ratees = sum(1 for e in ecarts if e > IMAGE_RATEE_MS)
        pc = 100.0 * ratees / len(ecarts)
        sortie.append(ligne("écart médian", f"{med:.1f} ms", f"<= {SEUIL_CADENCE_MED_MS} ms", med <= SEUIL_CADENCE_MED_MS))
        sortie.append(ligne("écart p99", f"{p99:.1f} ms (max {ecarts[-1]:.1f})", f"<= {SEUIL_CADENCE_P99_MS} ms", p99 <= SEUIL_CADENCE_P99_MS))
        sortie.append(ligne(f"images ratées (> {IMAGE_RATEE_MS:.0f} ms)", f"{ratees} / {len(ecarts)} ({pc:.2f} %)", f"<= {SEUIL_RATEES_PCT} %", pc <= SEUIL_RATEES_PCT))
    else:
        sortie.append("  [À REVOIR ] aucun écart exploitable")
    sortie.append("")

    # 3. Thread UI pendant les traits.
    debuts = [d for d, _ in fenetres]

    def dans_trait(ts):
        i = bisect.bisect_right(debuts, ts) - 1
        return i >= 0 and ts <= fenetres[i][1]

    sortie.append("Thread UI pendant les traits")
    dof = sorted(r.dur / 1e6 for r in tranches("s.name = 'Choreographer#doFrame'") if dans_trait(r.ts))
    if dof:
        longs = sum(1 for d in dof if d > DOFRAME_LONG_MS)
        pc = 100.0 * longs / len(dof)
        sortie.append(ligne(
            f"doFrame > {DOFRAME_LONG_MS:.0f} ms",
            f"{longs} / {len(dof)} ({pc:.1f} %) ; médiane {statistics.median(dof):.1f} ms, max {dof[-1]:.1f} ms",
            f"<= {SEUIL_DOFRAME_PCT} %", pc <= SEUIL_DOFRAME_PCT,
        ))
    else:
        sortie.append("  [À REVOIR ] aucun Choreographer#doFrame pendant les traits")
    recompo = [r for r in tranches("s.name in ('Recomposer:recompose', 'Compose:recompose')") if dans_trait(r.ts)]
    par_s = len(recompo) / duree_s if duree_s else 0.0
    moy = statistics.fmean([r.dur / 1e6 for r in recompo]) if recompo else 0.0
    sortie.append(ligne(
        "recompositions Compose", f"{len(recompo)} soit {par_s:.1f}/s (moyenne {moy:.1f} ms)",
        f"<= {SEUIL_RECOMPO_PAR_S}/s", par_s <= SEUIL_RECOMPO_PAR_S,
    ))
    sortie.append("")

    # 4. Coût d'une image front par quart de trait (traits d'au moins 40 images).
    sortie.append("Coût esq.drawFront par quart de trait (traits >= 40 images)")
    dur_par_ts = {r.ts: r.dur / 1e6 for r in front}
    longs_traits = [t for t in traits if len(t) >= 40]
    if not longs_traits:
        sortie.append("  [À REVOIR ] aucun trait assez long : tracer un trait lent d'une seconde ou plus")
    for t in sorted(longs_traits, key=len, reverse=True)[:3]:
        quarts = cout_par_quart([dur_par_ts[x] for x in t])
        ok = max(quarts) <= SEUIL_COUT_FRONT_MS and quarts[3] <= SEUIL_DERIVE_COUT * max(quarts[0], 0.1)
        sortie.append(ligne(
            f"trait de {len(t)} images", " / ".join(f"{q:.2f}" for q in quarts) + " ms",
            f"<= {SEUIL_COUT_FRONT_MS} ms et dernier quart <= {SEUIL_DERIVE_COUT} x premier", ok,
        ))
    return sortie


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("trace", help="fichier .pftrace")
    ap.add_argument("--paquet", default="esquisse", help="fragment du nom de processus (défaut : esquisse)")
    args = ap.parse_args(argv)
    try:
        from perfetto.trace_processor import TraceProcessor
    except ImportError:
        print("Module perfetto absent : pip install perfetto", file=sys.stderr)
        return 1
    tp = TraceProcessor(trace=args.trace)
    try:
        print("\n".join(analyser(tp, args.paquet)))
    finally:
        tp.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
