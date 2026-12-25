#!/usr/bin/env python3
"""Suite de tests d'interface scriptée pour Esquisse sur émulateur Android."""

import argparse
import sys
import time
import traceback
from pathlib import Path

ICI = Path(__file__).resolve().parent
sys.path.insert(0, str(ICI))

from appareil import Appareil, Echec  # noqa: E402


# --- Aides de scénario ---

def zone_toile(a: Appareil):
    """Zone centrale de la toile (hors barres haute/latérales)."""
    l, h = a.taille_ecran()
    return (int(l * 0.22), int(h * 0.22), int(l * 0.78), int(h * 0.78))


def fermer_conseils(a: Appareil):
    for cle in ("tip_got_it", "onboarding_tip_close"):
        a.taper_si_present(cle, pause=0.2)


def ouvrir_studio(a: Appareil, onglet=None):
    """Ouvre le panneau Studio et sélectionne éventuellement un onglet (clé strings.xml)."""
    if a.trouver("atelier_exit_to_carnet", par="texte") is None:
        a.taper("atelier_workspace_label", par="texte")
        a.attendre_element("atelier_exit_to_carnet", par="texte", delai=6)
    if onglet is not None:
        a.taper(onglet, par="texte")


def fermer_studio(a: Appareil):
    if a.trouver("atelier_exit_to_carnet", par="texte") is not None:
        a.taper("atelier_exit_to_carnet", par="texte")
        a.attendre_disparition("atelier_exit_to_carnet", par="texte", delai=5)


def assurer_sur_toile(a: Appareil):
    """Garantit qu'on est sur une feuille ouverte (toile prête)."""
    for _ in range(4):
        if a.trouver("liquify_push", par="texte") is not None:
            a.taper_si_present("action_close", par="tout")
        if a.trouver("action_back_gallery", par="desc") is not None:
            fermer_studio(a)
            fermer_conseils(a)
            a.taper_si_present("sel_clear", par="tout")
            return
        if a.trouver("onboarding_skip", par="texte") is not None:
            a.taper("onboarding_skip", par="texte")
            time.sleep(0.5)
            a.taper_si_present("icebreaker_blank", par="texte")
            a.attendre_element("action_back_gallery", par="desc", delai=10)
            fermer_conseils(a)
            return
        if a.trouver("feuillet_new_button", par="texte") is not None:
            if not a.taper_si_present("Sheet 1", par="texte"):
                a.taper("feuillet_new_button", par="texte")
            a.attendre_element("action_back_gallery", par="desc", delai=10)
            fermer_conseils(a)
            return
        r = a.arbre()
        if not any(n.paquet == "fr.esquisse.app" for n in r.parcourir()):
            a.sh("am start -W -n fr.esquisse.app/fr.pilmil.esquisse.MainActivity")
            time.sleep(0.8)
            continue
        # Un dialogue ou panneau modal bloque peut-être l'écran : revenir en arrière
        (
            a.taper_si_present("action_cancel", par="tout")
            or a.taper_si_present("action_close", par="tout")
            or a.retour()
        )


def attendre_toile_stable(a: Appareil, zone, delai=3.0):
    """Attend que deux captures successives de la toile soient identiques (fin de voile ou toast)."""
    fin = time.monotonic() + delai
    precedente = a.image()
    while time.monotonic() < fin:
        time.sleep(0.25)
        courante = a.image()
        mod, _, _ = precedente.differences(courante, zone=zone, seuil=8)
        if mod <= 5:
            return courante
        precedente = courante
    return precedente


def exiger_diff_toile(avant, apres, zone, min_pixels=15, message="la toile n'a pas changé"):
    mod, tot, _ = avant.differences(apres, zone=zone)
    if mod < min_pixels:
        raise Echec(f"{message} ({mod}/{tot} pixels modifiés)")
    return mod


def exiger_toile_proche(avant, apres, zone, max_pixels=40, message="la toile aurait dû revenir à l'état initial"):
    mod, tot, _ = avant.differences(apres, zone=zone)
    if mod > max_pixels:
        raise Echec(f"{message} ({mod}/{tot} pixels encore différents)")
    return mod


# --- Scénarios ---

def test_01_onboarding(a: Appareil):
    """Premier lancement propre, passage de l'accueil, arrivée sur la toile."""
    a.reinitialiser(effacer=True)
    a.attendre_element("onboarding_skip", par="texte", delai=20)
    # Vérifier la présence des choix d'accueil
    a.attendre_element("onboarding_tool_finger", par="texte", delai=5)
    a.attendre_element("onboarding_tool_stylus", par="texte", delai=5)
    a.taper("onboarding_skip", par="texte")
    time.sleep(0.6)
    a.taper_si_present("icebreaker_blank", par="texte")
    a.attendre_element("action_back_gallery", par="desc", delai=12)
    fermer_conseils(a)
    for desc in ("tool_brushes_menu", "color_swatch", "action_undo", "action_redo", "tools_menu_title"):
        a.attendre_element(desc, par="desc", delai=5)
    a.attendre_element("atelier_workspace_label", par="texte", delai=5)


def test_02_dessin_gestes_annuler(a: Appareil):
    """Tracé, annuler/rétablir (boutons et gestes 2/3 doigts), zoom, gomme/brosse."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Tracer un trait en zigzag au centre et vérifier le diff pixels
    img0 = attendre_toile_stable(a, z)
    a.geste(
        [(int(l * 0.32), int(h * 0.40)), (int(l * 0.68), int(h * 0.46)), (int(l * 0.34), int(h * 0.56))],
        duree=260,
    )
    time.sleep(0.35)
    img1 = a.image()
    exiger_diff_toile(img0, img1, z, min_pixels=15, message="le trait au crayon n'apparaît pas sur la toile")

    # 2. Annuler par bouton
    a.taper("action_undo", par="desc", pause=0.4)
    img_undo = attendre_toile_stable(a, z, delai=1.5)
    exiger_toile_proche(img0, img_undo, z, max_pixels=40, message="annuler par bouton n'a pas effacé le trait")

    # 3. Rétablir par bouton
    a.taper("action_redo", par="desc", pause=0.35)
    img_redo = a.image()
    exiger_diff_toile(img0, img_redo, z, min_pixels=20, message="rétablir par bouton n'a pas restauré le trait")

    # 4. Annuler par geste 2 doigts, puis rétablir par geste 3 doigts
    cx, cy = l // 2, h // 2
    a.taper_multi([(cx - 80, cy), (cx + 80, cy)])
    time.sleep(0.45)
    img_undo2 = a.image()
    exiger_toile_proche(img0, img_undo2, z, max_pixels=40, message="le tap à 2 doigts n'a pas annulé le trait")

    a.taper_multi([(cx - 100, cy), (cx, cy), (cx + 100, cy)])
    time.sleep(0.45)
    img_redo2 = a.image()
    exiger_diff_toile(img0, img_redo2, z, min_pixels=20, message="le tap à 3 doigts n'a pas rétabli le trait")

    # 5. Bascule rapide vers la gomme, gommage, puis retour brosse
    bascule = a.attendre_element("Switch to eraser", contient=True, par="desc", delai=5)
    a.toucher(*bascule.centre)
    time.sleep(0.3)
    a.attendre_element("Active tool: eraser", contient=True, par="desc", delai=5)
    a.geste(
        [(int(l * 0.32), int(h * 0.40)), (int(l * 0.68), int(h * 0.46)), (int(l * 0.34), int(h * 0.56))],
        duree=260,
    )
    time.sleep(0.35)
    img_gomme = a.image()
    exiger_diff_toile(img_redo2, img_gomme, z, min_pixels=10, message="la gomme n'a pas modifié la toile")
    retour_brosse = a.attendre_element("Active tool: eraser", contient=True, par="desc", delai=5)
    a.toucher(*retour_brosse.centre)
    time.sleep(0.3)
    a.attendre_element("Switch to eraser", contient=True, par="desc", delai=5)

    # 6. Pincement 2 doigts (zoom) puis réinitialisation éventuelle
    a.pincer(cx, cy, 90, 200, duree=260)
    time.sleep(0.3)
    a.pincer(cx, cy, 200, 90, duree=260)
    time.sleep(0.3)


def test_03_brosses_et_couleurs(a: Appareil):
    """Changement de brosse, création d'une brosse personnalisée, panneau couleur et tracé."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Ouvrir Brosses, sélectionner Pen, vérifier l'outil actif
    a.taper("tool_brushes_menu", par="desc")
    a.attendre_element("brush_section_presets", par="texte", delai=5)
    a.taper("tool_pen", par="texte")
    a.attendre_element("Active tool: Pen", contient=True, par="desc", delai=5)

    # 2. Créer une brosse personnalisée puis fermer
    a.taper("tool_brushes_menu", par="desc")
    a.taper("brush_new", par="texte")
    a.attendre_element("brush_editor_title_new", par="texte", delai=5)
    a.taper("action_ok", par="texte")
    time.sleep(0.35)
    # Revenir au crayon ou stylo et fermer le popover s'il reste ouvert
    if a.trouver("brush_section_presets", par="texte") is not None:
        a.taper("tool_pen", par="texte")

    # 3. Ouvrir Couleur, changer d'harmonie et de palette, tracer
    a.taper("color_swatch", par="desc")
    a.attendre_element("palette_vivid", par="texte", delai=5)
    a.taper("harmony_triad", par="texte")
    a.taper("palette_vivid", par="texte")
    # Fermer le panneau couleur en tapant sur le bouton couleur
    a.taper("color_swatch", par="desc")
    time.sleep(0.25)

    avant = a.image()
    a.glisser(int(l * 0.30), int(h * 0.62), int(l * 0.70), int(h * 0.62), duree=220)
    time.sleep(0.35)
    apres = a.image()
    exiger_diff_toile(avant, apres, z, min_pixels=15, message="le trait après changement de brosse/couleur n'est pas visible")


def test_04_calques_studio(a: Appareil):
    """Studio → Calques : ajout, tracé, visibilité, paramètres de calque (dupliquer, verrouiller, supprimer)."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    ouvrir_studio(a, "atelier_tab_layers")
    # Ajouter un calque
    a.taper("layer_add", par="desc")
    a.attendre_element("Active layer 2 of 2", contient=True, par="desc", delai=5)

    # Fermer Studio, tracer en diagonale sur le calque 2
    fermer_studio(a)
    avant_trait = attendre_toile_stable(a, z, delai=1.5)
    a.glisser(int(l * 0.35), int(h * 0.32), int(l * 0.65), int(h * 0.44), duree=220)
    time.sleep(0.35)
    apres_trait = a.image()
    exiger_diff_toile(avant_trait, apres_trait, z, min_pixels=15, message="le trait sur le calque 2 n'apparaît pas")

    # Rouvrir Studio → Calques, masquer le calque actif et vérifier que la toile change
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_visible", par="desc", index=0)
    fermer_studio(a)
    masque = a.image()
    exiger_diff_toile(apres_trait, masque, z, min_pixels=15, message="masquer le calque 2 n'a pas changé l'affichage")

    # Réafficher le calque 2, ouvrir ses réglages et le dupliquer puis supprimer
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_visible", par="desc", index=0)
    a.taper("layer_more", par="desc", index=0)
    dup = a.defiler_jusqua("layer_duplicate", max_essais=5)
    a.toucher(*dup.centre)
    time.sleep(0.35)
    a.attendre_element("of 3", contient=True, par="desc", delai=5)

    # Supprimer le calque dupliqué (le panneau de réglages reste ouvert)
    a.taper("layer_delete", par="tout")
    time.sleep(0.3)
    a.taper_si_present("action_delete", par="texte")
    time.sleep(0.3)
    fermer_studio(a)


def test_05_toile_guides_et_recreation(a: Appareil):
    """Studio → Toile : grille Isometric, symétrie Radial, tracé symétrique et recréation d'activité."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    ouvrir_studio(a, "atelier_tab_canvas")
    a.taper("sym_radial", par="texte")
    a.taper("grid_iso", par="texte")
    fermer_studio(a)

    # Tracer dans le quadrant supérieur gauche ; avec symétrie radiale, le quadrant droit doit aussi changer
    zone_droite = (int(l * 0.55), int(h * 0.25), int(l * 0.80), int(h * 0.75))
    avant = a.image()
    a.glisser(int(l * 0.28), int(h * 0.44), int(l * 0.36), int(h * 0.52), duree=240)
    time.sleep(0.35)
    apres = a.image()
    exiger_diff_toile(avant, apres, zone_droite, min_pixels=10, message="la symétrie radiale n'a pas reflété le trait")

    # Recréation d'activité par changement de police
    try:
        a.sh("settings put system font_scale 1.3")
        time.sleep(1.5)
        a.verifier_vivant()
        a.attendre_element("atelier_workspace_label", par="texte", delai=10)
    finally:
        a.sh("settings put system font_scale 1.0")
        time.sleep(1.0)

    a.verifier_vivant()
    # Vérifier que la symétrie radiale (6 branches) survit à la recréation, puis remettre à None
    ouvrir_studio(a, "atelier_tab_canvas")
    radial_conserve = a.trouver("branches", contient=True, par="texte") is not None
    a.taper("sym_off", par="texte", index=0)
    if a.trouver("grid_off", par="texte", index=1) is not None:
        a.taper("grid_off", par="texte", index=1)
    fermer_studio(a)
    if not radial_conserve:
        raise Echec("la symétrie radiale a été perdue après recréation de l'activité")


def test_06_remplissage_et_degrade(a: Appareil):
    """Studio → Outils : Remplissage (Fill) et Dégradé (Gradient)."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Remplissage
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("actions_fill", par="texte")
    a.attendre_element("fill_stop", par="texte", delai=5)
    avant = a.image()
    a.toucher(int(l * 0.50), int(h * 0.50))
    time.sleep(0.5)
    apres = a.image()
    exiger_diff_toile(avant, apres, z, min_pixels=50, message="le remplissage n'a pas modifié la toile")
    a.taper("fill_stop", par="texte")
    a.attendre_disparition("fill_stop", par="texte", delai=5)
    # Annuler le remplissage pour garder une toile lisible
    a.taper("action_undo", par="desc", pause=0.35)

    # 2. Dégradé
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("gradient_title", par="texte")
    fermer_studio(a)
    avant_deg = a.image()
    a.glisser(int(l * 0.30), int(h * 0.45), int(l * 0.70), int(h * 0.55), duree=260)
    time.sleep(0.4)
    if a.taper_si_present("xf_apply", par="texte"):
        time.sleep(0.4)
    apres_deg = a.image()
    exiger_diff_toile(avant_deg, apres_deg, z, min_pixels=50, message="le dégradé n'a pas modifié la toile")
    a.taper("action_undo", par="desc", pause=0.35)


def test_07_selection_et_transformation(a: Appareil):
    """Studio → Outils → Sélection : lasso, Transformation, Miroir H, Appliquer, Terminer."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("actions_selection", par="texte")
    a.attendre_element("sel_done", par="texte", delai=5)

    # Tracer un lasso fermé au centre
    x0, y0 = int(l * 0.30), int(h * 0.38)
    x1, y1 = int(l * 0.70), int(h * 0.62)
    a.geste([(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)], duree=320)
    time.sleep(0.4)

    a.taper("sel_transform", par="texte")
    a.attendre_element("xf_apply", par="texte", delai=5)
    a.taper_si_present("xf_mirror_h", par="texte")
    a.taper("xf_apply", par="texte")
    time.sleep(0.35)
    a.taper_si_present("sel_done", par="texte")
    a.attendre_disparition("sel_done", par="texte", delai=5)
    a.taper_si_present("sel_clear", par="tout")


def test_08_texte_et_fluidite(a: Appareil):
    """Studio → Outils : outil Texte (saisie + pose) et Fluidité (Liquify)."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Texte
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("tool_text", par="texte")
    a.attendre_element("text_apply", par="desc", delai=5)
    # Toucher le champ EditText et saisir un texte
    champ = a.attendre(
        lambda r: next((n for n in r.parcourir() if n.classe == "EditText"), None),
        delai=5,
        description="champ de saisie Texte",
    )
    a.toucher(*champ.centre)
    time.sleep(0.45)
    a.saisir("Esquisse")
    time.sleep(0.3)
    a.taper_si_present("text_font_serif", par="texte")
    avant = a.image()
    a.taper("text_apply", par="desc")
    time.sleep(0.5)
    apres = a.image()
    exiger_diff_toile(avant, apres, z, min_pixels=15, message="le texte placé n'apparaît pas sur la toile")

    # 2. Fluidité (Liquify)
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("liquify_title", par="texte")
    a.attendre_element("liquify_push", par="texte", delai=5)
    a.glisser(int(l * 0.40), int(h * 0.48), int(l * 0.60), int(h * 0.54), duree=260)
    time.sleep(0.35)
    a.taper("action_close", par="tout")
    a.attendre_disparition("liquify_push", par="texte", delai=5)


def test_09_historique_et_variantes(a: Appareil):
    """Studio → Outils → Historique : recul d'étape, avance, création d'une variante, fermeture."""
    assurer_sur_toile(a)
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("history_short", par="texte")
    a.attendre_element("history_close", par="tout", delai=6)
    a.taper_si_present("tip_got_it", par="texte")

    a.taper_si_present("history_prev_step", par="desc")
    time.sleep(0.3)
    a.taper_si_present("history_next_step", par="desc")
    time.sleep(0.3)

    if a.taper_si_present("history_fork", par="texte"):
        time.sleep(1.0)
        fermer_conseils(a)
        # Vérifier que la variante s'ouvre avec une toile non noire et un calque actif
        img = a.image()
        l, h = a.taille_ecran()
        r, g, b = img.point(l // 2, h // 2)
        if r + g + b < 30:
            raise Echec(f"la toile de la variante est noire au centre (RGB={r},{g},{b})")
        if a.trouver("Active layer", contient=True, par="desc") is None:
            raise Echec("aucun calque actif après ouverture de la variante")
    a.taper_si_present("history_close", par="tout")
    a.attendre_element("action_back_gallery", par="desc", delai=6)


def test_10_animation(a: Appareil):
    """Studio → Outils → Animation : ajout d'image, pelure d'oignon, suppression, fermeture."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("anim_short", par="texte")
    a.attendre_element("anim_add_frame", par="texte", delai=6)
    a.taper("anim_add_frame", par="texte")
    time.sleep(0.35)
    # Tracer sur l'image 2
    a.glisser(int(l * 0.35), int(h * 0.40), int(l * 0.65), int(h * 0.45), duree=220)
    time.sleep(0.3)
    a.taper_si_present("anim_onion_prev", par="texte")
    a.taper_si_present("anim_del_frame", par="texte")
    a.taper("anim_close", par="texte")
    a.attendre_disparition("anim_add_frame", par="texte", delai=5)


def test_11_parametres_et_guide(a: Appareil):
    """Studio → Paramètres (onglets Dessin/Gestes/Interface) puis Galerie → Apprendre."""
    assurer_sur_toile(a)
    ouvrir_studio(a)
    a.taper("atelier_settings", par="desc")
    a.attendre_element("settings_title", par="texte", delai=5)
    for onglet in ("Gestures", "Interface", "Drawing"):
        a.taper_si_present(onglet, par="texte")
    a.retour()
    fermer_studio(a)

    # Retour Galerie et ouverture du guide « Learn »
    a.taper("action_back_gallery", par="desc")
    a.attendre_element("feuillet_new_button", par="texte", delai=8)
    a.taper("learn_title", par="texte")
    a.attendre_element("guide_tab_gestures", par="texte", delai=6)
    a.taper_si_present("guide_tab_brushes", par="texte")
    a.taper("guide_close", par="tout")
    a.attendre_element("feuillet_new_button", par="texte", delai=6)


def test_12_galerie_carnets_persistance(a: Appareil):
    """Galerie : nouvelle feuille, recherche, dé d'inspiration, nouveau carnet, relance à froid."""
    if a.trouver("feuillet_new_button", par="texte") is None:
        fermer_studio(a)
        a.taper("action_back_gallery", par="desc")
        a.attendre_element("feuillet_new_button", par="texte", delai=8)

    # 1. Dé d'inspiration (Roll a prompt)
    a.taper("prompt_dice_cd", par="desc")
    a.attendre_element("prompt_dialog_title", par="texte", delai=5)
    a.taper_si_present("prompt_another", par="texte")
    a.taper_si_present("action_cancel", par="texte") or a.retour()

    # 2. Recherche puis effacement
    champ = a.attendre(
        lambda r: next((n for n in r.parcourir() if n.classe == "EditText"), None),
        delai=5,
        description="champ de recherche galerie",
    )
    a.toucher(*champ.centre)
    time.sleep(0.2)
    a.saisir("Sheet 1")
    time.sleep(0.35)
    a.attendre_element("Sheet 1", par="texte", delai=5)
    a.taper_si_present("gallery_search_clear", par="desc") or a.saisir("")
    time.sleep(0.3)

    # 3. Créer un nouveau carnet
    a.taper("carnet_new_button", par="texte")
    a.attendre_element("carnet_new_title", par="texte", delai=5)
    a.taper("action_create", par="texte")
    a.attendre_element("Notebook 2", par="texte", delai=5)

    # 4. Créer une nouvelle feuille dans ce carnet, tracer, revenir à la galerie
    a.taper("feuillet_new_button", par="texte")
    a.attendre_element("action_back_gallery", par="desc", delai=10)
    fermer_conseils(a)
    l, h = a.taille_ecran()
    a.glisser(int(l * 0.35), int(h * 0.45), int(l * 0.65), int(h * 0.55), duree=200)
    time.sleep(0.3)
    a.taper("action_back_gallery", par="desc")
    a.attendre_element("feuillet_new_button", par="texte", delai=8)

    # 5. Relance à froid : l'appli doit redémarrer proprement et conserver Notebook 2
    a.relancer()
    a.attendre(
        lambda r: a.trouver("feuillet_new_button", racine=r, par="texte") is not None
        or a.trouver("action_back_gallery", racine=r, par="desc") is not None,
        delai=15,
        description="redémarrage après force-stop",
    )
    if a.trouver("action_back_gallery", par="desc") is not None:
        a.taper("action_back_gallery", par="desc")
        a.attendre_element("feuillet_new_button", par="texte", delai=8)
    a.attendre_element("Notebook 2", par="texte", delai=6)


SCENARIOS = [
    ("01_onboarding", test_01_onboarding),
    ("02_dessin_gestes_annuler", test_02_dessin_gestes_annuler),
    ("03_brosses_et_couleurs", test_03_brosses_et_couleurs),
    ("04_calques_studio", test_04_calques_studio),
    ("05_toile_guides_et_recreation", test_05_toile_guides_et_recreation),
    ("06_remplissage_et_degrade", test_06_remplissage_et_degrade),
    ("07_selection_et_transformation", test_07_selection_et_transformation),
    ("08_texte_et_fluidite", test_08_texte_et_fluidite),
    ("09_historique_et_variantes", test_09_historique_et_variantes),
    ("10_animation", test_10_animation),
    ("11_parametres_et_guide", test_11_parametres_et_guide),
    ("12_galerie_carnets_persistance", test_12_galerie_carnets_persistance),
]

try:
    from parcours_etendus import SCENARIOS_ETENDUS  # noqa: E402
    SCENARIOS.extend(SCENARIOS_ETENDUS)
except ImportError:
    pass


def main():
    p = argparse.ArgumentParser(description="Suite de tests d'interface Esquisse sur émulateur.")
    p.add_argument("--liste", action="store_true", help="Afficher la liste des scénarios et quitter.")
    p.add_argument("--filtre", default="", help="Sous-chaînes séparées par des virgules pour filtrer les scénarios.")
    p.add_argument("--installer", default="", help="Chemin d'un APK à installer avant de lancer la suite.")
    p.add_argument("--serie", default=None, help="Numéro de série adb (-s).")
    p.add_argument("--sortie", default="/tmp/esquisse-parcours", help="Dossier des captures en cas d'échec.")
    p.add_argument("--arret-echec", action="store_true", help="Arrêter dès le premier échec.")
    args = p.parse_args()

    if args.liste:
        for nom, fn in SCENARIOS:
            print(f"{nom:34s} {(fn.__doc__ or '').strip()}")
        return 0

    motifs = [m.strip() for m in args.filtre.split(",") if m.strip()]
    selection = [
        (nom, fn) for nom, fn in SCENARIOS
        if not motifs or any(m in nom for m in motifs)
    ]
    if not selection:
        print(f"Aucun scénario ne correspond au filtre : {args.filtre}", file=sys.stderr)
        return 2

    sortie = Path(args.sortie)
    a = Appareil(serie=args.serie)
    if args.installer:
        a.installer(args.installer)
    a.connecter()

    reussis = 0
    echecs = 0
    t_debut = time.monotonic()
    try:
        for nom, fn in selection:
            t0 = time.monotonic()
            try:
                fn(a)
                a.verifier_vivant()
                dt = time.monotonic() - t0
                print(f"OK   {nom:34s} ({dt:.1f}s)", flush=True)
                reussis += 1
            except Exception as err:
                dt = time.monotonic() - t0
                echecs += 1
                cap = sortie / f"{nom}.png"
                try:
                    a.capture(cap)
                    (sortie / f"{nom}.txt").write_text(
                        f"{err}\n\nÉcran : {a.resume_ecran()}\n\n{traceback.format_exc()}",
                        encoding="utf-8",
                    )
                except Exception:
                    cap = None
                detail = str(err).splitlines()[0]
                suffixe = f" [capture: {cap}]" if cap else ""
                print(f"FAIL {nom:34s} ({dt:.1f}s) : {detail}{suffixe}", flush=True)
                if args.arret_echec:
                    break
                # Relancer proprement l'activité pour éviter qu'un état cassé ne fasse échouer la suite
                try:
                    a.relancer()
                    time.sleep(1.0)
                except Exception:
                    pass
    finally:
        try:
            a.sh("settings put system font_scale 1.0")
            a.sh("wm size reset")
        except Exception:
            pass
        a.deconnecter()

    total_dt = time.monotonic() - t_debut
    print(f"\nBilan : {reussis}/{len(selection)} réussis, {echecs} échoué(s) en {total_dt:.1f}s.")
    return 0 if echecs == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
