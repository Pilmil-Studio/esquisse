# Esquisse

Application libre de dessin et de croquis sur tablette et mobile, conçue pour être **100 % hors-ligne, sans publicité, sans traceur et sans compte**.

Développée par **Pilmil Studio** (France).

---

## Pourquoi Esquisse ?

Sur Android, l'offre de dessin se résume souvent à trois impasses :
- Des applications freemium chargées de publicités, d'abonnements et de fonctions sociales intrusives (**ibisPaint X**, **HiPaint**).
- Des portages de logiciels de bureau très complets mais lourds et peu ergonomiques au doigt sur un écran 10" ou avec 2 Go de RAM (**Krita**).
- Des applications libres trop basiques pour l'illustration (**Fossify Paint**, **Pocket Paint**).

**Esquisse** vise le créneau manquant : un **carnet de dessin tactile, léger et souverain**, inspiré des meilleurs codes ergonomiques des tablettes (toile quasi plein écran, gestes directs, curseurs latéraux au pouce) et utilisable **même sur des tablettes modestes sans stylet actif**.

---

## Principes directeurs

- **100 % hors-ligne** : aucune permission réseau dans le manifeste, aucune télémétrie, aucun compte tiers.
- **Frugalité universelle** : architecture par tuiles et budget mémoire adaptatif pour tourner proprement dès 2 Go de RAM (y compris `armeabi-v7a` / Android 11+), tout en profitant des écrans 120 Hz sur matériel récent.
- **Pensé pour le doigt et le stylet passif** : stabilisation du trait, effilement cinématique (*taper* selon la vitesse) et rejet de paume logiciel.
- **Divulgation progressive** :
  - **Mode *Carnet*** par défaut (épuré, anti-page blanche, 4–5 outils immédiats).
  - **Mode *Atelier*** dépliable en un geste (calques, masques d'écrêtage, symétrie, guides).
- **Formats ouverts** : sauvegarde et échange en **OpenRaster (`.ora`)** compatible Krita/GIMP, export PNG/JPG.

---

## Documentation du projet

- [Feuille de route (`ROADMAP.md`)](ROADMAP.md)
- [Spécification des fonctionnalités (`specs/fonctionnalites.md`)](specs/fonctionnalites.md)
- [UX & Onboarding première utilisation (`specs/ux-onboarding.md`)](specs/ux-onboarding.md)
- [Dossier de conception & recherche (`docs/conception.md`)](docs/conception.md)
- [Architecture du moteur (`docs/architecture.md`)](docs/architecture.md)
- [Tâches du test de faisabilité (`docs/taches-phase1.md`)](docs/taches-phase1.md)
