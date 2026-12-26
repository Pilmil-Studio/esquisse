(function () {
  var INDEX = [
    { t: "Carnet vs Atelier", c: "Démarrer", u: "demarrer.html#carnet-atelier", k: "carnet atelier espace simple avance" },
    { t: "Galerie, carnets & variantes", c: "Démarrer", u: "demarrer.html#galerie", k: "galerie carnet feuillet variante pdf dossier" },
    { t: "Papier, teinte et grain", c: "Démarrer", u: "demarrer.html#papier", k: "papier grain lisse uni vellum aquarelle fond" },
    { t: "Croquis libre temporisé", c: "Démarrer", u: "demarrer.html#croquis-libre", k: "croquis libre minuteur chrono" },

    { t: "Gestes tactiles & annulation", c: "Gestes & interface", u: "gestes-interface.html#gestes", k: "2 doigts 3 doigts zoom rotation annuler retablir" },
    { t: "Stylet, rejet de paume & survol", c: "Gestes & interface", u: "gestes-interface.html#stylet", k: "stylet s-pen usi emr apple pencil paume survol curseur" },
    { t: "QuickMenu & menu radial aveugle", c: "Gestes & interface", u: "gestes-interface.html#radial", k: "quickmenu menu radial aveugle raccourci geste" },
    { t: "Mode téléphone & clavier", c: "Gestes & interface", u: "gestes-interface.html#telephone", k: "telephone mobile portrait feuille basse clavier" },

    { t: "Familles de brosses & dynamique", c: "Brosses & matière", u: "brosses-matiere.html#brosses", k: "crayon encre feutre fusain aquarelle gouache esqbrush" },
    { t: "Import de brosses (.abr, .gbr, PNG)", c: "Brosses & matière", u: "brosses-matiere.html#import-abr", k: "abr gbr png pointe bitmap import lot" },
    { t: "Mélange spectral Kubelka-Munk", c: "Brosses & matière", u: "brosses-matiere.html#spectral", k: "kubelka munk spectral melange pigment bleu jaune vert" },
    { t: "Papier actif, mie-de-pain & impasto 2,5D", c: "Brosses & matière", u: "brosses-matiere.html#matiere", k: "papier actif mie de pain gomme impasto relief 2.5d" },

    { t: "Roue chromatique & comparaison", c: "Couleurs & palettes", u: "couleurs-palettes.html#roue", k: "couleur roue tsl precedent actif memoire" },
    { t: "Palette vivante & harmonies", c: "Couleurs & palettes", u: "couleurs-palettes.html#harmonies", k: "palette vivante zorn triade complementaire analogue" },
    { t: "ColorDrop & pipette", c: "Couleurs & palettes", u: "couleurs-palettes.html#colordrop", k: "colordrop glisser deposer pipette loupe" },

    { t: "Calques, groupes & écrêtage", c: "Calques & masques", u: "calques-masques.html#groupes", k: "calque groupe imbrique ecretage opacite fusion w3c" },
    { t: "Masques de fusion 8 bits", c: "Calques & masques", u: "calques-masques.html#masques", k: "masque fusion 8 bits inverser appliquer" },
    { t: "Calques de réglage", c: "Calques & masques", u: "calques-masques.html#reglages", k: "reglage non destructif courbes balance tsl" },

    { t: "Sélections lasso, rectangle & baguette", c: "Sélections & retouches", u: "selections-retouches.html#selection", k: "selection lasso rectangle ellipse baguette magique" },
    { t: "Remplissage sous le trait", c: "Sélections & retouches", u: "selections-retouches.html#sous-trait", k: "remplissage breche sous trait encrage" },
    { t: "Fluidité, clonage & maillage", c: "Sélections & retouches", u: "selections-retouches.html#retouches", k: "fluidite liquify clonage maillage warp courbes balance" },
    { t: "Gomme d'intersection d'encrage", c: "Sélections & retouches", u: "selections-retouches.html#gomme-intersection", k: "gomme intersection trait depassement encrage" },

    { t: "Grilles & perspective 1–3 points", c: "Guides & symétrie", u: "guides-symetrie.html#perspective", k: "grille isometrique tiers perspective point fuite" },
    { t: "Symétrie miroir, radiale & organique", c: "Guides & symétrie", u: "guides-symetrie.html#symetrie", k: "symetrie miroir radiale organique variation" },
    { t: "Guides gestuels & règles parallèles", c: "Guides & symétrie", u: "guides-symetrie.html#guides-geste", k: "fuyante ellipse regle parallele lignes vitesse" },

    { t: "Texte rééditable (TTF/OTF)", c: "Texte, BD & animation", u: "texte-bd-animation.html#texte", k: "texte police ttf otf reediter" },
    { t: "Planches BD & pré-contrôle impression", c: "Texte, BD & animation", u: "texte-bd-animation.html#bd", k: "bd manga cases gouttiere coupe fond perdu impression" },
    { t: "Animation & pelure d'oignon", c: "Texte, BD & animation", u: "texte-bd-animation.html#animation", k: "animation frise pelure oignon gif mp4" },
    { t: "Séances de croquis chronométrés", c: "Texte, BD & animation", u: "texte-bd-animation.html#etudes", k: "etude chronometree modele vivant planche contact" },

    { t: "Frise d'historique & journal vivant", c: "Atelier & historique", u: "atelier-historique.html#historique", k: "historique frise journal vivant bifurquer calque" },
    { t: "Rétroviseur d'atelier & vignette", c: "Atelier & historique", u: "atelier-historique.html#retroviseur", k: "retroviseur nb negatif miroir vignette timbre poste" },
    { t: "Atelier à deux (.esqpatch) & multi-réf", c: "Atelier & historique", u: "atelier-historique.html#tandem", k: "tandem esqpatch collaboration hors ligne pureref reference" },

    { t: "Formats d'export (PNG, ORA, PSD, PDF, MP4)", c: "Exports & authenticité", u: "exports-authenticite.html#exports", k: "png jpg ora psd pdf mp4 timelapse camera atelier" },
    { t: "Authenticité & Clé d'atelier 12 mots", c: "Exports & authenticité", u: "exports-authenticite.html#authenticite", k: "authenticite cle atelier 12 mots bip39 qr pdf" },
    { t: "Vérificateur local sans stockage", c: "Exports & authenticité", u: "exports-authenticite.html#verificateur", k: "verifier oeuvre tsr ots esqproof zero stockage" }
  ];

  var input = document.getElementById("man-search");
  var list = document.getElementById("man-search-results");
  if (!input || !list) return;

  function norm(s) {
    return s.toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "");
  }

  function render() {
    var q = norm(input.value.trim());
    while (list.firstChild) list.removeChild(list.firstChild);
    if (!q) return;
    var hits = INDEX.filter(function (item) {
      return norm(item.t + " " + item.c + " " + item.k).indexOf(q) !== -1;
    }).slice(0, 12);
    if (!hits.length) {
      var empty = document.createElement("li");
      empty.textContent = "Aucun résultat pour « " + input.value.trim() + " ».";
      list.appendChild(empty);
      return;
    }
    hits.forEach(function (item) {
      var li = document.createElement("li");
      var a = document.createElement("a");
      a.href = item.u;
      a.textContent = item.t;
      var sm = document.createElement("small");
      sm.textContent = item.c;
      a.appendChild(sm);
      li.appendChild(a);
      list.appendChild(li);
    });
  }

  input.addEventListener("input", render);
})();
