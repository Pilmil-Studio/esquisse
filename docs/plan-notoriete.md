# Plan de notoriété d'Esquisse

Objectif : qu'Esquisse soit la réponse évidente à « appli de dessin pour tablette Android modeste, libre et sans compte ».
Aucune télémétrie : les indicateurs sont publics (étoiles, téléchargements GitHub, installations Play Console, mentions, retours).

## Diagnostic au 27 décembre 2026

- Produit solide (v1.3.1, 14 langues, ORA/PSD, variantes), mais 0 étoile au 27 décembre 2026 (description et sujets du dépôt ajoutés ce jour-là), aucune présence hors GitHub et Play.
- Site en français seulement, aperçu social réduit à l'icône, pas de page en anglais.
- Pas de distribution F-Droid alors que le public visé (libre, hors ligne) la fréquente.
- Les engagements (aucune permission, aucun traceur, pas d'IA générative) sont le meilleur argument et sont peu visibles.

## Principes

1. Montrer l'interaction réelle (capture, GIF, démo), pas des slogans.
2. Un seul message : dessiner sur une tablette modeste, hors ligne, sans compte, format ouvert.
3. Aller là où les gens cherchent : stores, listes d'alternatives, communautés de dessin et de logiciel libre.
4. Rien de promis qui ne soit mesuré : pas de chiffre de performance sans banc.

## Lots

### Lot A — Vitrine (fait dans cette branche)
- [x] README anglais : liens d'installation, captures, arguments.
- [x] Site : aperçu social dédié, page `/en/`, `hreflang`, plan du site.
- [x] Description, page d'accueil et sujets du dépôt GitHub.
- [ ] Vidéo courte (20 s) du trait au doigt sur tablette modeste : à tourner par Quentin sur l'appareil témoin.

### Lot B — Distribution
- [ ] F-Droid : demande d'inclusion dans `fdroiddata` (métadonnées prêtes dans `fastlane/`, `version.properties` lu par F-Droid). Brouillon de métadonnées : `docs/marketing/fdroid/fr.esquisse.app.yml`, non testé avec `fdroid build`; textes : [lancement.md](marketing/lancement.md). Action de Quentin : ouvrir la demande.
- [ ] Fiches Play en français et en anglais : captures tablette à jour (voir `docs/marketing/`), texte court centré sur « hors ligne, sans compte, tablettes modestes ».
- [ ] IzzyOnDroid (dépôt tiers avec APK signé GitHub) : plus rapide que F-Droid.
- [ ] Listes d'alternatives : AlternativeTo (Procreate, Infinite Painter, Sketchbook), LibreAlt, Android Open Source apps.

### Lot C — Lancement public (textes prêts, publication par Quentin)
- [ ] Publications dans `docs/marketing/lancement.md` : Reddit (r/androidapps, r/opensource, r/learnart pour le dessin), Journal du Hacker, LinuxFr, Mastodon.
- [ ] Show HN seulement avec la vidéo et un lien direct vers l'APK.
- [ ] Un fil par plateforme, réponse aux commentaires dans la journée.

### Lot D — Preuve par l'usage
- [ ] Recruter 10 testeurs (tablettes d'entrée de gamme, écoles, ateliers de dessin) via le groupe de tests Play.
- [ ] Publier 3 dessins faits dans Esquisse (avec accord) et les timelapses MP4 associés : l'appli produit son propre contenu.
- [ ] Tâches P1 à P3 de la feuille de route (premier dessin en moins d'une minute) : un onboarding fluide convertit mieux que n'importe quelle annonce.

### Lot E — Différenciation durable
- [ ] Preuve de création humaine hors ligne (spec 20) : argument rare face aux images générées.
- [ ] Mode téléphone validé, puis iPad (phase 7) pour élargir l'audience.
- [ ] Notes de version lisibles à chaque publication (site, Play, GitHub).

## Indicateurs (à relever chaque mois, sans collecte dans l'appli)
Étoiles et forks, téléchargements des versions GitHub, installations et notes Play Console, rang dans les recherches « dessin hors ligne tablette », nombre d'issues ouvertes par des inconnus.

## Ce qui dépend de Quentin
Vidéo sur tablette, demandes F-Droid et IzzyOnDroid, publications dans les communautés, captures Play, publication sur le store.
