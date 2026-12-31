# 23. Atelier à deux hors ligne

Piste 13 de la ROADMAP.

## Besoin

Deux personnes partent du même dessin (copie par archive `.esqj`, ou variante), dessinent chacune de leur côté, puis l'une reprend le travail de l'autre. Aucun réseau : le fichier passe par le sélecteur du système.

## Pourquoi pas une fusion des journaux

Le prototype `TandemSession::mergePatches` unissait les enregistrements par `seq` : les deux copies réutilisent les mêmes numéros, donc le travail distant à `seq` égal était écarté. Renuméroter ne suffit pas : un `UNDO` du pair annulerait un geste local, les deux copies attribuent les mêmes identifiants aux calques créés après la séparation, et un remplissage rejoué sur d'autres pixels change de forme. Le prototype est retiré.

## Fusion à trois

1. Ancêtre : plus long préfixe commun des deux journaux, hors enregistrements de provenance (genèse et sessions diffèrent d'une copie à l'autre). Sans genèse identique ni trait, remplissage ou import commun, les dessins sont refusés comme non apparentés.
2. L'ancêtre, la copie reçue et la copie locale sont comparés calque par calque (pixels par tuile, opacité, mode de fusion, écrêtage), par identifiant. Un calque absent de l'ancêtre est nouveau, même si les deux copies lui ont donné le même identifiant.
3. Ce que le pair a changé arrive en calques ajoutés au dessin local, sous un identifiant neuf, avec un enregistrement `FORK_LAYER` : aucun calque local n'est modifié, et chaque calque reçu s'annule.

| Cas chez le pair | Résultat | Compteur |
|---|---|---|
| Nouveau calque, ou calque vide à l'ancêtre | ajouté, visible | `added` |
| Calque commun modifié, intact en local | sa version au-dessus du calque local, masquée | `versions` |
| Calque commun modifié des deux côtés (ou retiré en local) | sa version, masquée | `conflicts` |
| Calque commun retiré | rien n'est retiré | `removed_by_peer` |
| Calque de réglage, lié, transformé ou porteur d'un masque changé, dossier réglé | non repris | `skipped` |

Un calque reçu se range après la chaîne écrêtée de son voisin, pour ne jamais devenir la base d'un calque local. Un calque écrêté neuf rejoint sa base ; faute de base, il arrive masqué. Une image importée ne compte dans l'ancêtre que si les deux dossiers ont le même fichier.

Les calques de texte et vectoriels arrivent en pixels. Toile de taille différente : refus. Nombre de calques dépassé : refus avant toute écriture.

## Identité du pair et provenance

Le nom du calque reçu porte le libellé donné par l'appelant. `FORK_LAYER` passe en version de charge utile 2 pour un contenu venu d'un pair : la chaîne de provenance le déclare avec les contenus importés (`import_record_count`), pas comme une bifurcation interne. Une version antérieure de l'appli ne relit pas un document qui en contient.

## API

`es_doc_merge_peer(engine, peer_dir, label, report)` : `peer_dir` est un dossier de document (archive extraite). Le dossier local et celui du pair ne sont pas modifiés en dehors des enregistrements ajoutés au journal local.

## Limites

L'historique trait par trait du pair n'est pas repris (il reste dans son archive). Fusionner deux fois la même archive ajoute les calques deux fois.
