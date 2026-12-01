#!/usr/bin/env bash
# Validation complète v1.0 d'Esquisse sur tablette Android réelle (Samsung SM-T510).
# Prérequis : tablette branchée en USB avec débogage ADB actif (un seul appareil, ou ANDROID_SERIAL défini).
# Ce script réutilise scripts/scenario-memoire.sh sans modifier ni réinitialiser les carnets existants.
set -euo pipefail

DEPOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PAQUET="fr.esquisse.app"
APK_DEBUG="${1:-$DEPOT/app/build/outputs/apk/debug/app-debug.apk}"
APK_TEST="${2:-$DEPOT/app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk}"

if [[ "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
    cat <<AIDE
Usage : $(basename "$0") [app-debug.apk] [app-debug-androidTest.apk]

Enchaîne sur la tablette branchée :
  1. Contrôle ADB et affichage du modèle / RAM.
  2. Scénario mémoire instrumenté (scripts/scenario-memoire.sh) + relevé PSS.
  3. Test d'arrêt brutal (am kill) avec reprise de l'appli.
  4. Rappel de la liste de contrôle tactile v1.0 (5 min).
AIDE
    exit 0
fi

command -v adb >/dev/null 2>&1 || { echo "adb introuvable dans le PATH." >&2; exit 1; }
NB=$(adb devices | awk 'NR > 1 && $2 == "device"' | wc -l)
if [[ "$NB" -ne 1 && -z "${ANDROID_SERIAL:-}" ]]; then
    echo "Branchez exactement une tablette en ADB (trouvé : $NB) ou définissez ANDROID_SERIAL." >&2
    exit 1
fi

if [[ ! -f "$APK_DEBUG" || ! -f "$APK_TEST" ]]; then
    echo "APK manquants ; construction locale (:app:assembleDebug :app:assembleDebugAndroidTest)..."
    (cd "$DEPOT" && ./gradlew --console=plain :app:assembleDebug :app:assembleDebugAndroidTest)
fi

echo "=== 1. Scénario mémoire instrumenté ==="
"$DEPOT/scripts/scenario-memoire.sh" "$APK_DEBUG" "$APK_TEST"

echo
echo "=== 2. Test d'arrêt brutal (am kill) ==="
adb shell monkey -p "$PAQUET" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
sleep 2
adb shell am kill "$PAQUET" || true
sleep 1
adb shell monkey -p "$PAQUET" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
echo "Reprise lancée : vérifiez visuellement que le dernier feuillet ouvert est intact."

cat <<'CHECKLIST'

=== 3. Liste de contrôle tactile v1.0 (5 min sur SM-T510) ===
[ ] Tracé au doigt fluide sans sauts visibles (rééchantillonnage actif)
[ ] Zoom / pan / rotation à 2 doigts sans trait parasite
[ ] Gabarits 10" portrait et paysage + disposition droitier/gaucher
[ ] Import ORA / PSD et export ORA / PNG / JPG vers Images/Esquisse
[ ] (Si stylet actif disponible) Pression, inclinaison, bouton et gomme arrière

Une fois validé : reporter les valeurs PSS dans docs/conception.md §8 et cocher les cases finales de ROADMAP.md.
CHECKLIST
