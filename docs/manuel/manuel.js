(function () {
  var INDEX = [
    { t: "Carnet vs Atelier", c: "1. Démarrer", u: "demarrer.html#carnet-atelier", k: "carnet atelier espace simple avance pilule" },
    { t: "Galerie, carnets & variantes", c: "1. Démarrer", u: "demarrer.html#galerie", k: "galerie carnet feuillet variante pdf dossier sauvegarde" },
    { t: "Papier, teinte et grain (fond uni inclus)", c: "1. Démarrer", u: "demarrer.html#papier", k: "papier grain lisse uni vellum aquarelle fond posterieur" },
    { t: "Croquis libre", c: "1. Démarrer", u: "demarrer.html#croquis-libre", k: "croquis libre minuteur chrono distraction" },

    { t: "Gestes tactiles & annulation", c: "2. Gestes & interface", u: "gestes-interface.html#gestes", k: "2 doigts 3 doigts zoom rotation annuler retablir recentrer" },
    { t: "Stylet, rejet de paume & survol", c: "2. Gestes & interface", u: "gestes-interface.html#stylet", k: "stylet s-pen usi emr apple pencil paume survol curseur pression" },
    { t: "Menu rapide", c: "2. Gestes & interface", u: "gestes-interface.html#radial", k: "quickmenu menu rapide raccourci geste" },
    { t: "Mode téléphone, latéralité & clavier", c: "2. Gestes & interface", u: "gestes-interface.html#telephone", k: "telephone mobile portrait feuille basse clavier droitier gaucher" },

    { t: "Familles de brosses & studio de dynamique", c: "3. Brosses & matière", u: "brosses-matiere.html#brosses", k: "crayon encre feutre fusain aquarelle gouache esqbrush dynamique" },
    { t: "Import de brosses (.abr, .gbr, PNG)", c: "3. Brosses & matière", u: "brosses-matiere.html#import-abr", k: "abr gbr png pointe bitmap import lot" },

    { t: "Roue chromatique & comparaison de teintes", c: "4. Couleurs & palettes", u: "couleurs-palettes.html#roue", k: "couleur roue tsl precedent actif memoire" },
    { t: "Mes palettes", c: "4. Couleurs & palettes", u: "couleurs-palettes.html#harmonies", k: "palette gpl extraire dessin import export" },
    { t: "ColorDrop & pipette loupe", c: "4. Couleurs & palettes", u: "couleurs-palettes.html#colordrop", k: "colordrop glisser deposer pipette loupe calque" },

    { t: "Calques, groupes imbriqués & écrêtage", c: "5. Calques & masques", u: "calques-masques.html#groupes", k: "calque groupe imbrique ecretage opacite fusion w3c verrou alpha" },
    { t: "Masques de fusion 8 bits", c: "5. Calques & masques", u: "calques-masques.html#masques", k: "masque fusion 8 bits inverser appliquer editer" },
    { t: "Calques de réglage", c: "5. Calques & masques", u: "calques-masques.html#reglages", k: "reglage non destructif courbes balance tsl degrade" },

    { t: "Sélections lasso, rectangle & baguette", c: "6. Sélections & retouches", u: "selections-retouches.html#selection", k: "selection lasso rectangle ellipse baguette magique remplir effacer" },
    { t: "Remplissage et interstices", c: "6. Sélections & retouches", u: "selections-retouches.html#sous-trait", k: "remplissage breche interstice contour tolerance reference" },
    { t: "Maillage, Liquéfier, clonage, courbes & balance", c: "6. Sélections & retouches", u: "selections-retouches.html#retouches", k: "fluidite liquify clonage maillage warp courbes balance flou nettete" },

    { t: "Grilles & perspective 1–3 points", c: "7. Guides & symétrie", u: "guides-symetrie.html#perspective", k: "grille isometrique tiers perspective point fuite horizon" },
    { t: "Symétrie miroir et radiale", c: "7. Guides & symétrie", u: "guides-symetrie.html#symetrie", k: "symetrie miroir radiale branches" },
    { t: "Règle, ellipse et motif raccordable", c: "7. Guides & symétrie", u: "guides-symetrie.html#guides-geste", k: "regle ellipse motif raccord" },

    { t: "Texte rééditable (TTF / OTF)", c: "8. Texte & animation", u: "texte-bd-animation.html#texte", k: "texte police ttf otf reediter bulle" },
    { t: "Animation image par image & pelure d'oignon", c: "8. Texte & animation", u: "texte-bd-animation.html#animation", k: "animation frise pelure oignon gif mp4" },

    { t: "Frise d'historique et variantes", c: "9. Atelier & historique", u: "atelier-historique.html#historique", k: "historique frise variante etape retirer calque" },
    { t: "Image de référence", c: "9. Atelier & historique", u: "atelier-historique.html#tandem", k: "reference photo modele" },

    { t: "Formats d'export (PNG, ORA, PSD, SVG, PDF, MP4)", c: "10. Exports", u: "exports-authenticite.html#exports", k: "png jpg ora psd pdf mp4 svg timelapse" }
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
