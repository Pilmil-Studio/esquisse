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


def trace_synthetique(chemin, avancee_px):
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
    with open(chemin, "w") as f:
        json.dump({"traceEvents": ev}, f)


def lancer(avancee_px, attendu):
    from perfetto.trace_processor import TraceProcessor

    with tempfile.TemporaryDirectory() as d:
        chemin = os.path.join(d, "synth.json")
        trace_synthetique(chemin, avancee_px)
        tp = TraceProcessor(trace=chemin)
        try:
            texte = "\n".join(analyse.analyser(tp, "esquisse"))
        finally:
            tp.close()
    print(texte)
    assert "Traits : 1," in texte, texte
    assert attendu in texte, texte
    assert "première pointe front : médiane 12.5 ms, p95 12.5 ms, maximum 12.5 ms (n=1)" in texte, texte


if __name__ == "__main__":
    test_fonctions_pures()
    lancer(lambda i: 5.0, "[OK      ] avancée par image")  # vitesse constante : p90/p10 = 1
    lancer(lambda i: 4.0 if i % 2 else 6.0, "[À REVOIR] avancée par image")  # alternance 4/6 px : p90/p10 = 1,5
    print("Tests OK")
