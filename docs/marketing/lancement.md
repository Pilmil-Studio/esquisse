# Kit de lancement (brouillons, rien n'est publié)

## Phrase unique
FR : Esquisse est une appli de dessin libre pour tablettes Android modestes : au doigt ou au stylet, sans compte, sans pub, sans permission réseau.
EN: Esquisse is a free, open-source drawing app for low-end Android tablets: finger or stylus, no account, no ads, no network permission.

## Éléments à joindre
Captures `docs/marketing/out/{fr,en}/tablet_*.png`, vidéo du trait (à tourner), lien Play, lien APK, dépôt.

## Reddit / Mastodon (EN)
Titre : I built an offline drawing app for low-end Android tablets (open source, no account, no ads)
Corps : Esquisse started from a 2 GB RAM, 32-bit tablet that nothing else drew on smoothly. C++ tiled engine, stroke latency measured on each change, layers and blend modes, OpenRaster/PSD export, branch a variant from any past step of a drawing. No INTERNET permission at all, no generative AI. MPL-2.0. Feedback on stroke feel on your own device is what I need most. <liens>

## LinuxFr / Journal du Hacker (FR)
Titre : Esquisse, appli de dessin libre pour tablettes Android modestes
Corps : Esquisse est une appli de dessin sous MPL-2.0, sans compte ni permission réseau, pensée pour une tablette de 2 Go de RAM. Moteur C++ à tuiles, calques, formats ORA/PSD, frise d'historique avec variantes. Les retours sur le ressenti du trait sont les bienvenus. <liens>

## F-Droid (demande dans `fdroiddata`)
Fichier `metadata/fr.esquisse.app.yml` : Categories Graphics ; License MPL-2.0 ; SourceCode et IssueTracker : dépôt GitHub ; AutoUpdateMode Version ; UpdateCheckMode Tags ; le dépôt contient le sous-module `pilmil-core` (`submodules: true`) et le NDK 28.2.13676358. À vérifier avant d'ouvrir la demande : build reproductible sans Play Services, un seul `versionCode` par étiquette.

## AlternativeTo
Alternative à : Procreate, Infinite Painter, Autodesk Sketchbook. Étiquettes : open source, offline, Android, stylus.

Le brouillon complet de métadonnées F-Droid est dans `docs/marketing/fdroid/fr.esquisse.app.yml`. Il n'a pas été testé avec `fdroid build` : le valider avant d'ouvrir la demande.
