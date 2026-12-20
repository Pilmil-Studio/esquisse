# Esquisse — fin des vagues 6 et 7

La vague 5 est intégrée dans `main` depuis la PR #75. Les mesures de mémoire et de latence sur SM-T510 restent à documenter.

## Vague 6 — Brosses et retouche

- Dynamique de couleur et double pointe (#50). Les paramètres absents conservent le rendu des brosses existantes. La graine du trait détermine les variations par trait et par tampon. La seconde pointe module la couverture de la première. Vérifier la parité CPU, GLES et rejeu avant d’exposer les réglages avancés.
- Mélange humide. Faire évoluer le prélèvement pendant le geste avec un état clairsemé par tuile, une limite de mémoire et un séchage déterminé par les temps du journal. Vérifier le direct, l’annulation, la reprise et le timelapse avec des pigments et des délais fabriqués.
- Calques de réglage (#44). Courbes, balance des couleurs et carte de dégradé restent modifiables et composent la pile sous-jacente ou le calque écrêté sans modifier ses pixels. Vérifier la parité CPU/GLES, les groupes, l’alpha, l’annulation, la réouverture et les exports.
- Clonage (#46). Poser une source déplaçable sur le calque actif ou un calque visible. Préserver la source pendant le geste pour que le résultat reste déterministe en cas de recouvrement. Vérifier annulation, rejeu, verrou alpha et bords de tuiles.

## Vague 7 — Motifs, texte, animation et iPad

- Motifs (#47). Proposer la répétition en X, Y ou sur les deux axes. Comparer les coutures dans le direct, le rejeu et les exports PNG/ORA, avec des tampons qui traversent un bord ou un coin.
- Texte (#51). Conserver le texte, sa mise en forme et ses polices importées avec le feuillet. Rééditer le même calque après réouverture et après un aller-retour `.esqj`. Vérifier les polices manquantes, l’annulation et les transformations.
- Animation (#48). Relier la durée de maintien à l’identifiant stable du calque ou groupe. Les feuillets existants jouent chaque image pendant une pulsation. Le contrôle dans la frise adapte à la fois la lecture et les exports. Vérifier les délais GIF cumulés à la précision du centième de seconde, le nombre d’images MP4, la conservation de la durée après réouverture et la composition des groupes avec la pelure d’oignon.
- iPad. Extraire la logique pure vers `:shared`, vérifier les mêmes modèles sur Android et iPad et relier le moteur via `cinterop`. Intégrer la toile Metal et les entrées Pencil coalescées, pression, inclinaison et azimut. Couvrir les parcours hors ligne et ouvrir les mêmes feuillets sur les deux plateformes. Réserver les mesures 120 Hz, la latence et le rejet de paume aux essais sur iPad compatible.

## Validation et publication

Chaque lot passe les contrôles ciblés et les suites CI pertinentes avant sa fusion. Compiler et tester Android, les formats, le moteur, GLES et Metal avant la publication GitHub. Vérifier ensuite l’APK signé, sa somme SHA‑256 et la présence de l’ABI `armeabi-v7a`. Quentin prend en charge l’installation et la validation physique sur tablette.
