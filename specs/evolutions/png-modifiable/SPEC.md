# PNG modifiable

Depuis les actions d’un feuillet enregistré dans la galerie, « PNG modifiable » produit un fichier .png standard dont les pixels correspondent au rendu aplati du dessin. L’export PNG classique reste inchangé.

Avant l’export, un avertissement indique que le fichier est lisible sans mot de passe et contient aussi les calques masqués, les étapes annulées, les références et toutes les palettes personnelles. Aucun autre feuillet, aucune clé privée ni donnée de compte ne sont inclus. Un feuillet lié à une source externe doit être détaché avant export.

Le bloc auxiliaire privé esQU, placé avant IEND, transporte une archive ZIP dont les entrées sont préfixées par v1/. La lecture et l’écriture utilisent des fichiers temporaires et imposent une limite de 256 Mio à l’archive et à son contenu décompressé. Elle conserve l’état, les tuiles, le journal, l’annulation, les calques et masques, les ressources nécessaires au rejeu, les réglages du document, les références, les palettes et les justificatifs publics disponibles. Les préférences globales restent locales. Le fichier .pilmil demeure la sauvegarde chiffrée.

Dans le menu d’import de la galerie, « Ouvrir un PNG modifiable » vérifie le bloc et restaure un nouveau feuillet dans le carnet choisi. Les palettes sont fusionnées sans écraser les versions locales. Un PNG classique ou recompressé sans bloc reste une image aplatie. Les données corrompues, chemins imprévus, doublons et dépassements des limites de taille sont rejetés avant publication. Aucun dessin existant ne doit être remplacé.

## Vérification

Tester le décodage par un lecteur PNG ordinaire, la fidélité des pixels et la réouverture modifiable avec historique, masques et palettes. Couvrir les archives tronquées, les limites mémoire et l’absence de modifications après échec. Vérifier le parcours sur émulateur avec données fictives et captures en clair et sombre.
