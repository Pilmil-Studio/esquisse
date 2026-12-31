# Galerie et Atelier — dix évolutions

Périmètre validé le 28 décembre 2026. Première cible Android. Chaque lot circule sur sa branche avec une preuve reproductible et une relecture. L’application fonctionne hors ligne. Sur la SM-T510, conserver l’objectif de 200 Mio PSS et mesurer avant/après toute évolution du tracé.

| Lot | Résultat attendu | Preuve avant livraison |
|---|---|---|
| 1. Feuillets épinglés | Épingler et désépingler un feuillet dans son carnet. Les groupes de variantes restent contigus. | Persistance, ordre et compatibilité avec les carnets existants en JVM. Captures tablette en clair et sombre. |
| 2. Corbeille locale | Restaurer carnets et feuillets avec leur contenu, y compris les variantes. Traiter les collisions de noms et les liens entre feuillets. | Redémarrage après déplacement interrompu, restauration d’un groupe et contrôle de l’intégrité du dessin. |
| 3. Reprise par feuillet | Retrouver brosse, couleur, zoom et cadrage. Partir de la vue sauvegardée et gérer une brosse retirée depuis la fermeture. | Alterner deux feuillets après redémarrage, essayer portrait et paysage. |
| 4. Gabarits personnels | Enregistrer format, papier et structure de calques, puis créer un feuillet indépendant à partir du gabarit. | Recréer un document après redémarrage. Vérifier les documents anciens et les limites matérielles. |
| 5. Export par lot | Sélectionner et ordonner des feuillets. Exporter un PDF ou des PNG séparés. | Ordre et dimensions du PDF, noms en double, annulation et destination indisponible. |
| 6. Précontrôle d’export | Afficher dimensions, transparence et éléments susceptibles d’être aplatis selon le format. | Comparer les indications aux fichiers obtenus sur des documents de référence PNG, PDF, PSD et ORA. |
| 7. Comparaison de variantes | Faire glisser une séparation entre deux variantes à cadrage et zoom identiques. Réutiliser la frise. | Comparer et refermer deux variantes sans modifier les dessins, mesurer le pic mémoire sur tablette. |
| 8. Aperçu des réglages de brosse | Comparer le même geste avec deux réglages, appliquer le résultat choisi. | Rejouer le même échantillon, annuler, puis vérifier la latence lors du retour au tracé. |
| 9. Planches BD | Poser des guides de cases, de gouttières et de fond perdu compatibles avec l’impression. S’appuyer sur la PR #120 pour les guides déjà réalisés. | Vérifier les dimensions physiques du PDF et le sens de lecture. |
| 10. Alerte de stockage | Avant une opération lourde, avertir si l’espace disponible est insuffisant et permettre une autre destination quand Android la propose. | Simuler stockage plein, mesure indisponible et annulation. Vérifier la réouverture et le nettoyage des fichiers temporaires. |

## Lot 1 — plan d’implémentation

- [ ] Ajouter dans `LibraryRepository` une lecture et une mise à jour des épingles par carnet, avec écriture atomique. Un carnet existant démarre sans épingle. Les identifiants absents sont ignorés. Utiliser un fichier compagnon du carnet pour éviter le modèle partagé avec le lot Références.
- [ ] Dans `SheetOrganizer`, grouper en tête les familles épinglées après le tri courant. Épingler une variante épingle sa famille. Garder l’ordre relatif de chaque groupe et le tri manuel enregistré. L’export continue d’utiliser l’ordre du carnet.
- [ ] Raccorder le menu du feuillet et l’indicateur à `GalleryScreen` via `EsquisseApp`. Donner une action explicite au lecteur d’écran. Mettre à jour la galerie quand l’écriture aboutit. Garder la recherche et la reprise du dernier feuillet indépendantes des épingles.
- [ ] Couvrir les carnets existants, la réouverture, l’action inverse, les références obsolètes et le classement des familles avec `LibraryRepositoryTest` et `SheetOrganizerTest`. Lancer `./gradlew --no-daemon detekt :app:testDebugUnitTest`, après initialisation des sous-modules.
- [ ] Vérifier sur tablette en clair et sombre. Épingler un feuillet dans un carnet de test, vérifier sa place après relance, le désépingler, puis vérifier la place initiale. Conserver les captures et ouvrir la PR après contrôle du diff.
