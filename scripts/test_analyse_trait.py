"""Test de scripts/analyse-trait.py sur une trace JSON synthétique (aucune trace réelle). Lancer : python3 -I scripts/test_analyse_trait.py"""
import importlib.util
import json
import os
import sys
import tempfile

ICI = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("analyse_trait", os.path.join(ICI, "analyse-trait.py"))
analyse = importlib.util.module_from_spec(spec)
spec.loader.exec_module(analyse)


def test_fonctions_pures():
    assert analyse.decouper_traits([0, 16e6, 32e6, 500e6, 516e6]) == [[0, 16e6, 32e6], [500e6, 516e6]]
    assert analyse.cout_par_quart([1.0] * 8) == [1.0] * 4
    reguliers = [[5.0 + (i % 3) * 0.1 for i in range(70)]]
    assert len(analyse.avancees_vitesse_constante(reguliers)) >= 40
    irreguliers = [[1.0, 9.0] * 35]
    assert analyse.avancees_vitesse_constante(irreguliers) == []


def serie(hz, n, debut=0.0):
    """Horodatages (ns) d'images régulières à hz."""
    return [debut + i * 1e9 / hz for i in range(n)]


def intervalles_ms(ts):
    return [(b - a) / 1e6 for a, b in zip(ts, ts[1:])]


def pertes_de(ts, hz, changements=None):
    """Taux de pertes sur une série, découpée par mode puis par trait, comme le fait analyser()."""
    ecarts, perdues = 0, 0
    for mode, seg in analyse.segments_par_mode(ts, changements or [(0, hz)]):
        for trait in analyse.decouper_traits(seg):
            iv = intervalles_ms(trait)
            p, _ = analyse.echeances_perdues(iv, mode)
            perdues += p
            ecarts += len(iv)
    return perdues, perdues / (ecarts + perdues)


def test_echeances():
    for hz in (60, 90, 120, 144):
        pertes, taux = pertes_de(serie(hz, 200), hz)
        assert pertes == 0 and taux == 0.0, (hz, pertes)
    _, taux = pertes_de(serie(60, 200), 120)  # 60 images/s sur un écran 120 Hz
    assert abs(taux - 0.5) <= 0.02, taux
    # transition 120 -> 60 Hz : cadence régulière de chaque côté, aucune perte
    t120 = serie(120, 100)
    t60 = serie(60, 100, debut=t120[-1] + 1e9 / 60)
    chg = [(0, 120), (t60[0] - 1e6, 60)]
    assert [m for m, _ in analyse.segments_par_mode(t120 + t60, chg)] == [120, 60]
    assert pertes_de(t120 + t60, 120, chg)[0] == 0
    # image doublée : un intervalle de 2T = exactement une perte
    ts = serie(120, 50)
    del ts[20]
    assert pertes_de(ts, 120)[0] == 1
    # arrêt volontaire : coupe le trait, aucune perte
    pause = serie(120, 50) + serie(120, 50, debut=50 * 1e9 / 120 + GAP_PAUSE)
    assert len(analyse.decouper_traits(pause)) == 2
    assert pertes_de(pause, 120)[0] == 0
    assert analyse.cible_moteur_ms(90) == 5.5 and analyse.cible_moteur_ms(72) == 6.7


GAP_PAUSE = analyse.GAP_TRAIT_NS * 3


def test_reculs():
    xs = [0, 5, 10, 15, 20, 18, 23, 28, 33, 38]  # retour arrière de 2 px
    assert analyse.reculs_pointe([(x, 0) for x in xs]) == 1
    assert analyse.reculs_pointe([(x, 0) for x in range(0, 50, 5)]) == 0


def trace_synthetique(chemin, avancee_px, nouveaux=False):
    ev = [
        {"name": "process_name", "ph": "M", "pid": 1, "args": {"name": "fr.pilmil.esquisse.mesure"}},
        {"name": "thread_name", "ph": "M", "pid": 1, "tid": 1, "args": {"name": "main"}},
        {"name": "thread_name", "ph": "M", "pid": 1, "tid": 2, "args": {"name": "EsquisseGL"}},
    ]
    x = 100.0
    for i in range(120):
        x += avancee_px(i)
        t_us = 1_000_000 + i * 16_600
        ev.append({"name": "esq.drawFront q=1", "ph": "X", "pid": 1, "tid": 2, "ts": t_us, "dur": 1000})
        ev.append({"name": "AndroidOwner:onTouch", "ph": "X", "pid": 1, "tid": 1, "ts": t_us - 2000, "dur": 100})
        ev.append({"name": "Choreographer#doFrame", "ph": "X", "pid": 1, "tid": 1, "ts": t_us - 3000, "dur": 2000})
        if i == 0:
            ev.append({"name": "esq.firstTipDelayUs", "ph": "C", "pid": 1, "ts": t_us + 900, "args": {"value": 12500}})
        for nom, val in (("esq.tipX", int(x * 10)), ("esq.tipY", 3000)):
            ev.append({"name": nom, "ph": "C", "pid": 1, "ts": t_us + 900, "args": {"value": val}})
        if nouveaux:
            ev.append({"name": "esq.inputAgeUs", "ph": "C", "pid": 1, "ts": t_us + 900, "args": {"value": 4000}})
            ev.append({"name": "esq.histCount", "ph": "C", "pid": 1, "ts": t_us + 900, "args": {"value": 3}})
            if i == 0:
                for nom, val in (("esq.refreshHz", 60), ("esq.tool", 2), ("esq.tapNoFrame", 1)):
                    ev.append({"name": nom, "ph": "C", "pid": 1, "ts": t_us - 500, "args": {"value": val}})
    if nouveaux:
        ev.append({"name": "esq.tapNoFrame", "ph": "C", "pid": 1, "ts": t_us + 5000, "args": {"value": 3}})
    with open(chemin, "w") as f:
        json.dump({"traceEvents": ev}, f)


def lancer(avancee_px, attendu, nouveaux=False):
    from perfetto.trace_processor import TraceProcessor

    with tempfile.TemporaryDirectory() as d:
        chemin = os.path.join(d, "synth.json")
        trace_synthetique(chemin, avancee_px, nouveaux)
        tp = TraceProcessor(trace=chemin)
        try:
            texte = "\n".join(analyse.analyser(tp, "esquisse"))
        finally:
            tp.close()
    print(texte)
    assert "Traits : 1," in texte, texte
    assert attendu in texte, texte
    assert "première pointe front : médiane 12.5 ms, p95 12.5 ms, maximum 12.5 ms (n=1)" in texte, texte
    if nouveaux:
        for morceau in ("Mode 60 Hz", "[OK      ] échéances perdues", "[OK      ] temps moteur drawFront",
                        "stylet : 1 gestes", "âge de l'entrée à la réception : p50 4.0 ms",
                        "appuis terminés sans image : 2", "esq.drawMulti) : 0", "non mesurés"):
            assert morceau in texte, (morceau, texte)
        assert "cadence inconnue" not in texte, texte
    else:
        assert "cadence inconnue" in texte and "absent" in texte, texte


if __name__ == "__main__":
    test_fonctions_pures()
    test_echeances()
    test_reculs()
    lancer(lambda i: 5.0, "[OK      ] avancée par image")  # vitesse constante : p90/p10 = 1
    lancer(lambda i: 4.0 if i % 2 else 6.0, "[À REVOIR] avancée par image")  # alternance 4/6 px : p90/p10 = 1,5
    lancer(lambda i: 5.0, "[OK      ] avancée par image", nouveaux=True)  # compteurs récents
    print("Tests OK")
