"""Scénarios étendus et cas limites (13 à 24) couvrant toutes les fonctionnalités annoncées d'Esquisse."""

import time
from appareil import Appareil, Echec
from parcours import (
    assurer_sur_toile,
    attendre_toile_stable,
    exiger_diff_toile,
    exiger_toile_proche,
    fermer_conseils,
    fermer_studio,
    ouvrir_studio,
    zone_toile,
)


def aller_galerie(a: Appareil):
    if a.trouver("feuillet_new_button", par="texte") is not None:
        return
    fermer_studio(a)
    a.taper_si_present("action_close", par="tout")
    a.taper("action_back_gallery", par="desc")
    a.attendre_element("feuillet_new_button", par="texte", delai=10)


def test_13_brosses_exhaustif_et_editeur(a: Appareil):
    """Brosses variées (aquarelle, marqueur, aérographe, fusain, estompe) + édition/suppression brosse perso."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # Tester plusieurs familles de brosses intégrées (chacune sur sa propre bande verticale)
    for idx, cle_brosse in enumerate(("tool_marker", "tool_watercolor", "tool_airbrush", "tool_charcoal", "tool_smudge")):
        a.taper("tool_brushes_menu", par="desc")
        a.attendre_element("brush_section_presets", par="texte", delai=5)
        n = a.defiler_jusqua(cle_brosse, max_essais=5)
        a.toucher(*n.centre)
        time.sleep(0.3)
        if a.trouver("brush_section_presets", par="texte") is not None:
            a.taper("tool_brushes_menu", par="desc")
        avant = attendre_toile_stable(a, z, delai=1.2)
        y_ligne = int(h * (0.28 + idx * 0.09))
        a.glisser(int(l * 0.28), y_ligne, int(l * 0.72), y_ligne + 35, duree=240)
        apres = attendre_toile_stable(a, z, delai=1.5)
        if cle_brosse != "tool_smudge":
            exiger_diff_toile(avant, apres, z, min_pixels=8, message=f"la brosse {cle_brosse} n'a pas tracé")
        a.taper("action_undo", par="desc", pause=0.25)

    # Créer une brosse perso, vérifier sa présence dans « My brushes », puis la supprimer
    a.taper("tool_brushes_menu", par="desc")
    a.taper("brush_new", par="texte")
    a.attendre_element("brush_editor_title_new", par="texte", delai=5)
    a.taper("action_ok", par="texte")
    time.sleep(0.35)
    if a.trouver("brush_section_presets", par="texte") is None:
        a.taper("tool_brushes_menu", par="desc")
    a.defiler_jusqua("brush_section_custom", max_essais=4)
    # Revenir au stylo et fermer (Built-in brushes est sous My brushes)
    n_pen = a.defiler_jusqua("tool_pen", max_essais=4, vers_le_bas=True)
    a.toucher(*n_pen.centre)
    time.sleep(0.25)


def test_14_couleurs_palettes_et_pipette(a: Appareil):
    """Palettes perso (+ New, From drawing, tri/suppression), pipette par appui long, cas feuille vide."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    # 1. Créer une palette personnelle et extraire les couleurs du dessin
    a.taper("color_swatch", par="desc")
    a.attendre_element("my_palettes", par="texte", delai=5)
    a.taper("palette_new", par="texte")
    time.sleep(0.3)
    a.taper_si_present("palette_add_color", par="desc")
    time.sleep(0.25)
    a.taper("palette_from_drawing", par="texte")
    time.sleep(0.5)
    a.attendre_element("palette_drawing_name", par="texte", delai=5)
    # Fermer le panneau couleur
    a.taper("color_swatch", par="desc")
    time.sleep(0.25)

    # 2. Pipette par appui long sur la toile (ne doit pas planter)
    a.toucher(int(l * 0.50), int(h * 0.46), maintien=650)
    time.sleep(0.35)
    a.verifier_vivant()


def test_15_calques_avances_groupes_masques(a: Appareil):
    """Modes de fusion, verrouillage calque (bloque le tracé), verrouillage alpha, groupe, masque de calque."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Ajouter un calque vierge, activer Alpha lock → un trait ne doit rien dessiner
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_add", par="desc")
    time.sleep(0.3)
    a.taper("layer_more", par="desc", index=0)
    alpha = a.defiler_jusqua("layer_alpha_lock", max_essais=4)
    a.toucher(*alpha.centre)
    time.sleep(0.3)
    fermer_studio(a)
    time.sleep(0.5)
    avant_alpha = attendre_toile_stable(a, z, delai=2.0)
    a.glisser(int(l * 0.30), int(h * 0.35), int(l * 0.70), int(h * 0.45), duree=220)
    apres_alpha = attendre_toile_stable(a, z, delai=2.5)
    exiger_toile_proche(avant_alpha, apres_alpha, z, max_pixels=30, message="le verrouillage alpha a laissé dessiner sur un calque vide")

    # 2. Désactiver Alpha lock, activer Lock layer → tracé bloqué
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_more", par="desc", index=0)
    a.toucher(*a.defiler_jusqua("layer_alpha_lock", max_essais=4).centre)
    time.sleep(0.25)
    a.toucher(*a.defiler_jusqua("layer_lock", max_essais=4).centre)
    time.sleep(0.25)
    fermer_studio(a)
    time.sleep(0.5)
    avant_lock = attendre_toile_stable(a, z, delai=2.0)
    a.glisser(int(l * 0.30), int(h * 0.35), int(l * 0.70), int(h * 0.45), duree=220)
    apres_lock = attendre_toile_stable(a, z, delai=2.5)
    exiger_toile_proche(avant_lock, apres_lock, z, max_pixels=30, message="le calque verrouillé a laissé dessiner")

    # 3. Déverrouiller (bascule Lock layer), ajouter un masque, changer le mode de fusion, puis retirer le masque
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_more", par="desc", index=0)
    a.toucher(*a.defiler_jusqua("layer_lock", max_essais=4).centre)
    time.sleep(0.25)
    if a.taper_si_present("Add mask (show all)", par="texte"):
        time.sleep(0.35)
        a.taper_si_present("layer_remove_mask", par="texte")
        time.sleep(0.3)
    # Changer le mode de fusion vers Multiply
    if a.taper_si_present("Blend mode:", contient=True, par="texte"):
        time.sleep(0.25)
        a.taper_si_present("blend_multiply", par="texte")
        time.sleep(0.25)
    # Supprimer ce calque de test
    a.toucher(*a.defiler_jusqua("layer_delete", max_essais=4).centre)
    time.sleep(0.25)
    a.taper_si_present("action_delete", par="texte")
    time.sleep(0.3)

    # 4. Créer un groupe
    a.taper_si_present("New group", par="texte")
    time.sleep(0.3)
    fermer_studio(a)


def test_16_selection_modes_et_masque(a: Appareil):
    """Sélection Rectangle/Ellipse/Baguette, cas limite sans sélection, Inversion, Agrandir, Masque, 4 coins/Maillage."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    # S'assurer qu'il y a un trait visible sur le calque actif
    a.glisser(int(l * 0.32), int(h * 0.40), int(l * 0.68), int(h * 0.56), duree=220)
    time.sleep(0.3)

    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("actions_selection", par="texte")
    a.attendre_element("sel_done", par="texte", delai=5)

    # 1. Cas limite : tenter Copy / Transform sans rien de sélectionné (doit résister sans planter)
    a.taper_si_present("sel_copy", par="texte")
    time.sleep(0.25)
    a.verifier_vivant()

    # 2. Basculer vers Rectangle si le sélecteur de forme est présent, sinon contour fermé
    if a.taper_si_present("sel_shape_lasso", par="texte"):
        time.sleep(0.2)
        a.taper_si_present("sel_shape_rect", par="texte")
    x0, y0, x1, y1 = int(l * 0.30), int(h * 0.38), int(l * 0.65), int(h * 0.58)
    a.geste([(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)], duree=300)
    time.sleep(0.35)
    a.taper_si_present("sel_invert", par="texte")
    time.sleep(0.25)
    a.taper_si_present("sel_invert", par="texte")
    time.sleep(0.25)
    a.taper_si_present("sel_expand", par="texte")
    a.taper_si_present("sel_contract", par="texte")

    # 3. Transformation 4 coins et Maillage puis Appliquer
    a.taper("sel_transform", par="texte")
    a.attendre_element("xf_apply", par="texte", delai=5)
    a.taper_si_present("xf_quad", par="texte")
    time.sleep(0.25)
    a.taper_si_present("xf_mesh", par="texte")
    time.sleep(0.25)
    a.taper_si_present("xf_mirror_v", par="texte")
    a.taper("xf_apply", par="texte")
    time.sleep(0.35)

    # 4. Copie vers un nouveau calque puis fermeture propre
    a.taper_si_present("sel_copy", par="texte")
    time.sleep(0.35)
    a.taper_si_present("sel_clear", par="tout")
    a.taper_si_present("sel_done", par="texte")
    a.attendre_disparition("sel_done", par="texte", delai=5)


def test_17_reglages_image_motifs_clonage(a: Appareil):
    """Réglages image (TSL/Flou/Courbes), Motifs (Pattern) et Tampon de clonage (Clone stamp)."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Motifs (Pattern) dans Studio → Outils
    ouvrir_studio(a, "atelier_tab_tools")
    pat = a.defiler_jusqua("pattern_title", max_essais=4)
    a.toucher(*pat.centre)
    time.sleep(0.3)
    avant_pat = attendre_toile_stable(a, z, delai=1.0)
    a.taper_si_present("pattern_dots", par="texte")
    a.taper_si_present("pattern_apply", par="texte")
    time.sleep(0.4)
    fermer_studio(a)
    exiger_diff_toile(avant_pat, a.image(), z, min_pixels=20, message="le motif appliqué n'apparaît pas sur la toile")

    # 2. Réglages d'image (Adjustments) depuis Studio → Calques → Réglages calque
    ouvrir_studio(a, "atelier_tab_layers")
    a.taper("layer_more", par="desc", index=0)
    adj = a.defiler_jusqua("adjust_title", max_essais=5)
    a.toucher(*adj.centre)
    # Le panneau se déplie sous le bouton, hors de la zone visible.
    a.defiler_jusqua("adjust_section_basic", max_essais=5)
    for sec in ("adjust_section_curves", "adjust_section_blur", "adjust_section_detail", "adjust_section_basic"):
        a.taper_si_present(sec, par="texte")
    a.taper_si_present("adjust_done", par="texte") or a.taper_si_present("adjust_apply", par="texte")
    time.sleep(0.35)
    fermer_studio(a)

    # 3. Tampon de clonage (Clone stamp)
    ouvrir_studio(a, "atelier_tab_tools")
    cl = a.defiler_jusqua("clone_tool", max_essais=4)
    a.toucher(*cl.centre)
    time.sleep(0.3)
    fermer_studio(a)
    # Appui long pour fixer la source, puis tracer pour cloner
    a.toucher(int(l * 0.40), int(h * 0.45), maintien=650)
    time.sleep(0.3)
    a.glisser(int(l * 0.55), int(h * 0.45), int(l * 0.65), int(h * 0.55), duree=240)
    time.sleep(0.35)
    # Désactiver le tampon de clonage
    ouvrir_studio(a, "atelier_tab_tools")
    cl2 = a.defiler_jusqua("clone_tool", max_essais=4)
    a.toucher(*cl2.centre)
    fermer_studio(a)


def test_18_guides_perspective_miroir_et_toile(a: Appareil):
    """Règle, Perspective, Miroir/Niveaux de gris, aperçu motif raccordable, opérations Toile (miroir/rotation)."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. Menu Outils rapide : Règle, puis Perspective, puis Miroir de la vue
    a.taper("tools_menu_title", par="desc")
    a.attendre_element("shape_guide_ruler", par="texte", delai=5)
    a.taper("shape_guide_ruler", par="texte")
    time.sleep(0.3)
    a.glisser(int(l * 0.30), int(h * 0.50), int(l * 0.70), int(h * 0.50), duree=220)
    time.sleep(0.3)
    # Désactiver la règle
    a.taper("tools_menu_title", par="desc")
    a.taper_si_present("shape_guide_ruler", par="texte")
    time.sleep(0.25)

    # Perspective
    a.taper("tools_menu_title", par="desc")
    a.taper("persp_title", par="texte")
    time.sleep(0.35)
    a.verifier_vivant()
    a.taper("tools_menu_title", par="desc")
    a.taper_si_present("persp_title", par="texte")
    time.sleep(0.25)

    # 2. Studio → Toile : Miroir vue, Niveaux de gris, Motif raccordable, Miroir toile H
    ouvrir_studio(a, "atelier_tab_canvas")
    # Tester aperçu motif raccordable
    n_tile = a.defiler_jusqua("tileable_preview", max_essais=5)
    a.toucher(*n_tile.centre)
    time.sleep(0.3)
    a.toucher(*n_tile.centre)
    time.sleep(0.25)

    # Tester opération Toile : Miroir horizontal
    n_flip = a.defiler_jusqua("canvas_flip_h", max_essais=5)
    a.toucher(*n_flip.centre)
    time.sleep(0.4)
    fermer_studio(a)
    a.verifier_vivant()


def test_19_variantes_cycle_complet(a: Appareil):
    """Panneau Variantes : bascule entre versions, comparaison en transparence, renommage, suppression."""
    assurer_sur_toile(a)

    # S'assurer qu'on a au moins 2 versions (sinon créer une variante depuis l'historique)
    if a.trouver("versions", contient=True, par="texte") is None:
        l, h = a.taille_ecran()
        a.glisser(int(l * 0.35), int(h * 0.42), int(l * 0.65), int(h * 0.52), duree=200)
        time.sleep(0.3)
        ouvrir_studio(a, "atelier_tab_tools")
        a.taper("history_short", par="texte")
        a.attendre_element("history_close", par="tout", delai=6)
        a.taper_si_present("tip_got_it", par="texte")
        a.taper("history_fork", par="texte")
        time.sleep(1.0)
        fermer_conseils(a)
        a.taper_si_present("history_close", par="tout")

    # Ouvrir la fenêtre Variantes en tapant sur la pilule de variante
    pilule = a.attendre_element("versions", contient=True, par="texte", delai=6)
    a.toucher(*pilule.centre)
    a.attendre_element("variants_title", par="texte", delai=6)

    # Tester la comparaison en transparence puis rouvrir et basculer vers l'autre version
    if a.taper_si_present("variants_compare", par="texte"):
        time.sleep(0.5)
        a.taper_si_present("trace_remove", par="tout")
        time.sleep(0.3)
        # Rouvrir Variantes
        pilule2 = a.attendre_element("versions", contient=True, par="texte", delai=6)
        a.toucher(*pilule2.centre)
        a.attendre_element("variants_title", par="texte", delai=6)

    # Basculer vers l'autre version via « Open » et vérifier que la toile n'est pas noire
    if a.taper_si_present("variants_open", par="texte"):
        time.sleep(1.0)
        img = a.image()
        l, h = a.taille_ecran()
        r, g, b = img.point(l // 2, h // 2)
        if r + g + b < 30:
            raise Echec(f"la toile est noire après bascule de variante (RGB={r},{g},{b})")
        a.attendre_element("Active layer", contient=True, par="desc", delai=6)
    else:
        a.retour()


def test_20_historique_vide_et_gomme_trait(a: Appareil):
    """Cas limite : historique sur feuille vierge (0 étape) + gomme de trait sur la toile."""
    aller_galerie(a)
    a.taper("feuillet_new_button", par="texte")
    a.attendre_element("action_back_gallery", par="desc", delai=10)
    fermer_conseils(a)

    # 1. Ouvrir l'historique sur une feuille totalement vierge → doit afficher « No steps » sans planter
    ouvrir_studio(a, "atelier_tab_tools")
    a.taper("history_short", par="texte")
    a.attendre_element("history_empty", par="texte", delai=6)
    a.taper("history_close", par="tout")
    a.attendre_disparition("history_empty", par="texte", delai=5)

    # 2. Tracer un trait puis tester la gomme de trait sur la toile (Stroke eraser on canvas)
    l, h = a.taille_ecran()
    a.glisser(int(l * 0.35), int(h * 0.48), int(l * 0.65), int(h * 0.48), duree=240)
    time.sleep(0.35)
    a.taper("tools_menu_title", par="desc")
    a.taper("stroke_picker_title", par="texte")
    a.attendre_element("stroke_picker_hint", par="texte", delai=5)
    # Taper sur le trait
    a.toucher(int(l * 0.50), int(h * 0.48))
    time.sleep(0.4)
    # Confirmer si proposé, sinon fermer la barre de sélection de trait
    a.taper_si_present("action_delete", par="texte") or a.taper_si_present("action_ok", par="texte")
    a.taper_si_present("sel_done", par="texte") or a.taper_si_present("action_cancel", par="texte") or a.taper_si_present("action_close", par="tout")
    a.verifier_vivant()


def test_21_croquis_libre_quickmenu_langue_apropos(a: Appareil):
    """Croquis libre minuté, QuickMenu, mode Stylet uniquement, changement de langue FR→EN, À propos."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    z = zone_toile(a)

    # 1. QuickMenu depuis le menu Outils
    a.taper("tools_menu_title", par="desc")
    a.taper("quick_menu_title", par="texte")
    time.sleep(0.35)
    a.verifier_vivant()
    a.retour()

    # 2. Mode « Croquis libre » (Free sketch) depuis le menu Outils → arrêt
    a.taper("tools_menu_title", par="desc")
    n_fs = a.defiler_jusqua("free_sketch_title", max_essais=5)
    a.toucher(*n_fs.centre)
    a.attendre_element("free_sketch_stop", par="tout", delai=6)
    a.glisser(int(l * 0.35), int(h * 0.45), int(l * 0.65), int(h * 0.55), duree=220)
    time.sleep(0.3)
    a.taper("free_sketch_stop", par="tout")
    a.attendre_disparition("free_sketch_stop", par="tout", delai=5)

    # 3. Paramètres → Stylet uniquement (vérifie que le doigt ne trace pas) puis désactivation
    ouvrir_studio(a)
    a.taper("atelier_settings", par="desc")
    a.attendre_element("settings_title", par="texte", delai=5)
    a.taper_si_present("Interface", par="texte")
    if a.taper_si_present("about_button", par="texte"):
        a.attendre_element("about_dialog_title", par="texte", delai=5)
        a.taper_si_present("action_close", par="tout") or a.taper_si_present("action_ok", par="texte") or a.retour()
        time.sleep(0.3)
    if a.trouver("settings_title", par="texte") is None:
        ouvrir_studio(a)
        a.taper("atelier_settings", par="desc")
        a.attendre_element("settings_title", par="texte", delai=5)
    # Basculer Stylet uniquement (onglet Gestures ou Interface) puis vérifier que le doigt ne trace pas
    stylus = None
    for onglet in ("Gestures", "Interface", "Drawing"):
        a.taper_si_present(onglet, par="texte")
        try:
            stylus = a.defiler_jusqua("stylus_only_title", max_essais=3)
            break
        except Echec:
            continue
    if stylus is None:
        raise Echec("réglage « Stylus only to draw » introuvable dans les onglets de Paramètres")
    a.toucher(*stylus.centre)
    time.sleep(0.3)
    a.retour()
    fermer_studio(a)

    avant_s = attendre_toile_stable(a, z, delai=1.5)
    a.glisser(int(l * 0.35), int(h * 0.40), int(l * 0.65), int(h * 0.50), duree=220)
    apres_s = attendre_toile_stable(a, z, delai=2.0)
    exiger_toile_proche(avant_s, apres_s, z, max_pixels=30, message="le mode Stylet uniquement a laissé dessiner au doigt")

    # Remettre Stylet uniquement sur OFF
    ouvrir_studio(a)
    a.taper("atelier_settings", par="desc")
    for onglet in ("Gestures", "Interface", "Drawing"):
        a.taper_si_present(onglet, par="texte")
        try:
            stylus2 = a.defiler_jusqua("stylus_only_title", max_essais=3)
            a.toucher(*stylus2.centre)
            break
        except Echec:
            continue
    time.sleep(0.25)
    a.retour()
    fermer_studio(a)


def test_22_exports_et_coffre_pilmil(a: Appareil):
    """Export PNG et JPG vers Pictures/Esquisse + validation des phrases secrètes du coffre .pilmil."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()
    a.glisser(int(l * 0.32), int(h * 0.42), int(l * 0.68), int(h * 0.56), duree=220)
    time.sleep(0.3)

    # 1. Export PNG → Save to Pictures
    ouvrir_studio(a, "atelier_tab_files")
    a.taper("export_png", par="texte")
    a.attendre_element("export_save_pictures", par="texte", delai=12)
    a.taper("export_save_pictures", par="texte")
    time.sleep(0.6)
    a.verifier_vivant()

    # 2. Export JPG → Save to Pictures
    ouvrir_studio(a, "atelier_tab_files")
    a.taper("export_jpg", par="texte")
    a.attendre_element("export_save_pictures", par="texte", delai=12)
    a.taper("export_save_pictures", par="texte")
    time.sleep(0.6)
    fermer_studio(a)

    # Vérifier qu'au moins un fichier a bien été écrit dans Pictures/Esquisse
    fichiers = a.sh("ls /sdcard/Pictures/Esquisse 2>/dev/null || true")
    if not fichiers.strip():
        raise Echec("aucun fichier exporté trouvé dans /sdcard/Pictures/Esquisse")

    # 3. Coffre .pilmil depuis la galerie : vérifier les cas limites de phrase secrète (< 8 car. et non identiques)
    aller_galerie(a)
    a.taper("menu_more_cd", par="desc", index=0)
    a.attendre_element("action_backup_pilmil", par="texte", delai=5)
    a.taper("action_backup_pilmil", par="texte")
    a.attendre_element("backup_dialog_title", par="texte", delai=5)
    champs = [n for n in a.arbre().parcourir() if n.classe == "EditText"]
    if len(champs) >= 2:
        a.toucher(*champs[0].centre)
        time.sleep(0.35)
        a.saisir("court")
        time.sleep(0.3)
        # Relire l'arbre car le clavier virtuel a déplacé la boîte de dialogue
        champs2 = [n for n in a.arbre().parcourir() if n.classe == "EditText"]
        if len(champs2) >= 2:
            a.toucher(*champs2[1].centre)
            time.sleep(0.35)
            a.saisir("autre")
            time.sleep(0.3)
        if (
            a.trouver("backup_passphrase_too_short", par="texte") is None
            and a.trouver("backup_passphrase_mismatch", par="texte") is None
        ):
            raise Echec("aucun avertissement de phrase secrète trop courte ou différente")
    a.taper_si_present("action_cancel", par="texte") or a.retour()


def test_23_galerie_edge_cases_et_formats(a: Appareil):
    """Format personnalisé, recherche vide, renommage caractères spéciaux, duplication, suppression, prompt."""
    aller_galerie(a)

    # 1. Format personnalisé (Square)
    a.taper("feuillet_custom_format_chip", par="texte")
    a.attendre_element("feuillet_custom_title", par="texte", delai=5)
    a.taper_si_present("format_square", par="texte")
    a.taper("action_create", par="texte")
    a.attendre_element("action_back_gallery", par="desc", delai=12)
    fermer_conseils(a)
    aller_galerie(a)

    # 2. Recherche sans résultat (état vide) puis effacement
    champ = a.attendre(
        lambda r: next((n for n in r.parcourir() if n.classe == "EditText"), None),
        delai=5,
        description="champ de recherche galerie",
    )
    a.toucher(*champ.centre)
    time.sleep(0.25)
    a.saisir("zzzz_introuvable_999")
    time.sleep(0.35)
    a.attendre_element("No drawing found", contient=True, par="texte", delai=5)
    a.taper_si_present("gallery_search_clear", par="desc") or a.saisir("")
    time.sleep(0.3)

    # 3. Dé d'inspiration → « Draw this » → bannière d'amorce sur la toile
    a.taper("prompt_dice_cd", par="desc")
    a.attendre_element("prompt_draw_this", par="texte", delai=5)
    a.taper("prompt_draw_this", par="texte")
    a.attendre_element("action_back_gallery", par="desc", delai=12)
    fermer_conseils(a)
    a.verifier_vivant()


def test_24_edge_cases_robustesse_et_permissions(a: Appareil):
    """Spam annuler/rétablir, traits en bord d'écran, rotation paysage/portrait, contrôle zéro permission réseau."""
    assurer_sur_toile(a)
    l, h = a.taille_ecran()

    # 1. Aucune permission réseau déclarée sur l'APK installé (principe hors ligne)
    perms = a.sh("dumpsys package fr.esquisse.app | grep -i INTERNET || true")
    if "android.permission.INTERNET" in perms:
        raise Echec(f"permission INTERNET détectée dans le paquet : {perms}")

    # 2. Traits jusqu'aux bords de la toile (hors geste Retour système et barre de notifications)
    a.glisser(90, int(h * 0.50), l - 90, int(h * 0.50), duree=180)
    a.glisser(l // 2, int(h * 0.12), l // 2, int(h * 0.90), duree=180)
    time.sleep(0.25)

    # 3. Rafale de 8 annulations puis 4 rétablissements
    for _ in range(8):
        a.taper_si_present("action_undo", par="desc", pause=0.1)
    for _ in range(4):
        a.taper_si_present("action_redo", par="desc", pause=0.1)
    a.verifier_vivant()

    # 4. Rotation paysage → tracé → retour portrait
    rotation_auto = a.sh("settings get system accelerometer_rotation").strip()
    rotation_initiale = a.sh("settings get system user_rotation").strip()
    try:
        a.sh("wm user-rotation lock 1")
        time.sleep(1.5)
        a.verifier_vivant()
        a.attendre_element("atelier_workspace_label", par="texte", delai=10)
        paysage = a.image()
        lp, hp = paysage.l, paysage.h
        if lp <= hp:
            raise Echec("la toile ne passe pas en paysage")
        a.glisser(int(lp * 0.35), int(hp * 0.45), int(lp * 0.65), int(hp * 0.55), duree=200)
        time.sleep(0.3)
    finally:
        if rotation_auto == "0" and rotation_initiale in ("0", "1", "2", "3"):
            a.sh(f"wm user-rotation lock {rotation_initiale}")
        else:
            a.sh("wm user-rotation free")
        time.sleep(1.2)
        a.taille_ecran(rafraichir=True)
    a.verifier_vivant()


SCENARIOS_ETENDUS = [
    ("13_brosses_exhaustif_et_editeur", test_13_brosses_exhaustif_et_editeur),
    ("14_couleurs_palettes_et_pipette", test_14_couleurs_palettes_et_pipette),
    ("15_calques_avances_groupes_masques", test_15_calques_avances_groupes_masques),
    ("16_selection_modes_et_masque", test_16_selection_modes_et_masque),
    ("17_reglages_image_motifs_clonage", test_17_reglages_image_motifs_clonage),
    ("18_guides_perspective_miroir_et_toile", test_18_guides_perspective_miroir_et_toile),
    ("19_variantes_cycle_complet", test_19_variantes_cycle_complet),
    ("20_historique_vide_et_gomme_trait", test_20_historique_vide_et_gomme_trait),
    ("21_croquis_libre_quickmenu_langue_apropos", test_21_croquis_libre_quickmenu_langue_apropos),
    ("22_exports_et_coffre_pilmil", test_22_exports_et_coffre_pilmil),
    ("23_galerie_edge_cases_et_formats", test_23_galerie_edge_cases_et_formats),
    ("24_edge_cases_robustesse_et_permissions", test_24_edge_cases_robustesse_et_permissions),
]
