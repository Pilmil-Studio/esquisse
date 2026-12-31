# Gomme de traits : ce qui est pris en charge

La gomme de traits retire un trait passé, ou réduit son opacité, en rejouant le journal sans lui ou avec lui atténué. Le résultat est appliqué comme une entrée d’annulation ordinaire. Un aperçu montre le document obtenu avant toute écriture.

## Repérage sur la toile

La recherche porte sur les 512 dernières étapes et sur le calque actif. L’index est rangé par calque et par tuile ; des traits superposés sont départagés du plus récent au plus ancien.

Un trait n’est proposé que s’il se voit : calque et dossiers visibles, opacité non nulle, pixel non masqué et, pour un calque écrêté, pixel présent sur sa base (la base n’est pas interrogée si c’est un groupe ou un calque lié). Un calque verrouillé, ou placé dans un dossier verrouillé, est refusé par l’appli, sur la toile comme depuis la frise.

## Rejeu

| Situation | Sur la toile | Depuis la frise |
|---|---|---|
| Trait avec symétrie, sélection ou raccord de tuile | pris en charge | pris en charge |
| Gomme, estompe, aquarelle, mélange humide ou clonage plus récents sous le toucher | refusé avec message | pris en charge, ces opérations sont rejouées |
| Remplissage, transformation, maillage, fluidité, effacement de sélection ou import plus récents sur le calque | refusé avec message (la fluidité seulement sous son emprise) | pris en charge, ces opérations sont rejouées |
| Annulation ou rétablissement plus récents | refusé avec message | retrait permis seulement s’ils visent des traits peints (ou des copies de calque) après l’étape retirée, sans autre opération entre eux ; atténuation permise. Si un correctif antérieur doit aussi être réécrit, tout est refusé |
| Dégradé, texte, effet ou opération de toile plus récents | refusé avec message | pris en charge, ces opérations sont rejouées |
| Trait dans un masque, calque vectoriel, import raster | non proposé | refusé |
| Calque à alpha verrouillé | permis seulement si la transparence ne change pas | même règle |

Quand une opération rejouée dépendait des pixels retirés (remplissage qui suivait le trait, estompe qui l’étalait), son résultat change en conséquence. Seul le calque visé est modifié : un autre calque qui avait lu ces pixels (clonage, remplissage avec référence, fusion) garde les siens.

## Atténuation

L’opacité du trait est multipliée par 0,75, 0,5 ou 0,25 pendant le rejeu. Deux atténuations successives se multiplient. Le journal garde cette part dans l’enregistrement du retrait (version 2) ; un retrait simple garde le format d’origine. Une version antérieure de l’appli ne relit pas un document contenant une atténuation.

## Reste à mesurer

Temps de rejeu et mémoire sur tablette modeste, avec peinture, gommages, remplissages et transformations. Aucune mesure sur appareil à ce jour.
