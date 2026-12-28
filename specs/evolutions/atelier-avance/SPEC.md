# Atelier avancé sur tablette Android

Cette évolution ajoute dix parcours à l’Atelier. Les chantiers existants de la feuille de route restent suivis dans leurs branches. Le Carnet garde son entrée directe dans le dessin.

| Lot | Fonction | Preuve fonctionnelle et limite mémoire |
| --- | --- | --- |
| 1 | Aplats guidés par des marques colorées | Encrer une case, délimiter le calcul par une sélection, poser plusieurs marques et générer un calque annulable. Réutiliser les barrières du remplissage existant, limiter les tampons à la zone et libérer l’aperçu en quittant l’outil. |
| 2 | Transformation affine rééditable | Déplacer, pivoter et redimensionner un calque raster, rouvrir le feuillet et modifier les paramètres. Préserver les pixels d’origine et calculer la sortie par tuile. Contrôler le rendu exporté. |
| 3 | Estompe à reprise de couleur contrôlée | Tirer une couleur dans une seconde avec une brosse d’estompe et comparer le direct au rejeu. Réutiliser l’état de brosse et borner les lectures de la toile. Comparer la latence du trait au doigt et au stylet avant et après. |
| 4 | Images liées en animation | Lier deux images, modifier leur contenu partagé, puis détacher une image et la retoucher seule. Vérifier la réouverture et l’export animé. Partager les tuiles tant qu’elles sont identiques et imputer les aperçus au budget de session. |
| 5 | Jeu de sélections nommées | Mémoriser plusieurs zones d’une illustration et les retrouver après réouverture. Persister des masques clairsemés et charger la sélection active à la demande. |
| 6 | Compositions de visibilité nommées | Comparer des états d’éclairage ou de mise en page en basculant la visibilité des mêmes calques. Enregistrer des identifiants et des états de visibilité. |
| 7 | Calques liés entre feuillets d’un carnet | Réutiliser un élément commun dans deux feuillets et retrouver sa mise à jour après réouverture. Prévoir une action pour rendre la copie indépendante. Charger le contenu source par tuile et invalider les vignettes concernées. |
| 8 | Export par zones nommées | Définir plusieurs zones et exporter chacune en PNG transparent pour une planche d’illustrations. Produire les fichiers en série, par bandes, et exploiter le composite existant. |
| 9 | Bibliothèque locale de palettes avec nuances liées | Associer explicitement des aplats à des nuances d’une palette et recolorer ces aplats ensemble. Commencer par les aplats du lot 1. Persister les références de nuances et invalider les seules tuiles concernées. |
| 10 | Références de pose cadrées par feuillet | Recadrer une référence locale dans la planche flottante, conserver son cadrage par feuillet et prélever une couleur. Décoder une version à la taille d’affichage, avec accès à la source sur demande. Vérifier le périmètre de la planche multi-références de la PR 104 avant intégration. |

## Validation commune

Le plafond reste de 200 Mio PSS sur la SM-T510 de 2 Go de RAM. Rejouer le scénario mémoire existant sur des builds comparables, puis relever le pic pendant chaque opération et après un retour aux outils de dessin. Utiliser des documents synthétiques. Le budget inclut les caches d’aperçu et les tampons natifs et graphiques. Adapter le cache et le travail en cours au profil de l’appareil.

Le retard maximal observé doit rester strictement inférieur à 50 ms entre le mouvement du doigt ou du stylet et l’affichage du trait sur la SM-T510. Mesurer l’attaque et le mouvement continu, sur toile simple et sur une composition chargée avec les outils concernés actifs. Utiliser une vidéo à cadence connue pour la mesure physique et une trace Perfetto pour localiser les délais. Tenir compte de l’incertitude de la vidéo lors de la comparaison au plafond. Rapporter le maximum par scénario et par outil. Conserver les fonctionnalités actives pendant les essais comparatifs.

Livrer par petits lots indépendants avec réouverture, annulation et export contrôlés lorsque le contrat du document change. Vérifier les écrans Android en clair et sombre. Le lot 3 exige un essai du trait sur appareil. Les migrations de documents et le support des formats d’échange doivent être définis dans la spécification technique du lot concerné.

L’ordre retenu pour démarrer est le lot 1. Le lot 9 dépend des données du lot 1. Le lot 4 doit être coordonné avec le chantier animation. Les lots qui changent l’Atelier ou le moteur attendent la libération des fichiers réservés par les chantiers en cours.
