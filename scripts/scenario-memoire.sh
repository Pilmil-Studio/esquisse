#!/usr/bin/env bash
# Rejoue le scénario mémoire (ScenarioMemoireInstrumentedTest) sur la tablette branchée et range le relevé dans bancs/memoire/.
# Aucune compilation : on prend les APK produits par la CI (artefacts esquisse-debug-apk et esquisse-test-apk).
# Jamais de pm clear, uninstall ni connectedAndroidTest : seules `adb install -r` (données conservées) et `am instrument` servent.
set -euo pipefail

PAQUET_APPLI="fr.esquisse.app"
PAQUET_TEST="${PAQUET_APPLI}.test"
RUNNER="androidx.test.runner.AndroidJUnitRunner"
CLASSE="fr.pilmil.esquisse.memoire.ScenarioMemoireInstrumentedTest"
CSV_NOM="scenario-memoire.csv"
BUDGET_KO=$((200 * 1024))

aide() {
    cat <<AIDE
Usage : $(basename "$0") <app-debug.apk> <app-debug-androidTest.apk>

Installe les deux APK (adb install -r, sans effacer les données), lance uniquement
  am instrument -w -e class $CLASSE $PAQUET_TEST/$RUNNER
puis copie le relevé dans bancs/memoire/<date>-<modele>.csv, ajoute un dumpsys meminfo final
(<date>-<modele>.txt) et affiche le PSS maximal et son étape.

Prérequis : une seule tablette connectée en adb (sinon : export ANDROID_SERIAL=<série>).
APK : artefacts « esquisse-debug-apk » et « esquisse-test-apk » du dernier run de la CI.
AIDE
}

if [[ "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
    aide
    exit 0
fi
if [[ $# -ne 2 ]]; then
    aide >&2
    exit 2
fi
APK_APPLI="$1"
APK_TEST="$2"
[[ -f "$APK_APPLI" ]] || { echo "APK introuvable : $APK_APPLI" >&2; exit 1; }
[[ -f "$APK_TEST" ]] || { echo "APK introuvable : $APK_TEST" >&2; exit 1; }

DEPOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$DEPOT/bancs/memoire"

# Un seul appareil, modèle affiché.
NB=$(adb devices | awk 'NR > 1 && $2 == "device"' | wc -l)
if [[ "$NB" -ne 1 && -z "${ANDROID_SERIAL:-}" ]]; then
    echo "Il faut exactement un appareil connecté (trouvé : $NB). Sinon, définir ANDROID_SERIAL." >&2
    exit 1
fi
MODELE=$(adb shell getprop ro.product.model | tr -d '\r' | tr -c 'A-Za-z0-9\n' '-' | sed 's/-*$//')
echo "Appareil : $(adb shell getprop ro.product.manufacturer | tr -d '\r') $(adb shell getprop ro.product.model | tr -d '\r') (Android $(adb shell getprop ro.build.version.release | tr -d '\r'))"

echo "Installation (adb install -r, données conservées)..."
adb install -r "$APK_APPLI"
adb install -r "$APK_TEST"

echo "Scénario en cours (quelques minutes)..."
SORTIE=$(mktemp)
trap 'rm -f "$SORTIE"' EXIT
STATUT=0
adb shell am instrument -w -e class "$CLASSE" "$PAQUET_TEST/$RUNNER" | tee "$SORTIE" || STATUT=$?

mkdir -p "$DEST"
BASE="$DEST/$(date +%Y-%m-%d)-$MODELE"
# Emplacement externe d'abord, copie interne (run-as, appli de debug) en repli.
if ! adb pull "/sdcard/Android/data/$PAQUET_APPLI/files/$CSV_NOM" "$BASE.csv" > /dev/null 2>&1; then
    adb exec-out run-as "$PAQUET_APPLI" cat "files/$CSV_NOM" > "$BASE.csv"
fi
[[ -s "$BASE.csv" ]] || { echo "Relevé vide ou absent : le scénario a échoué avant l'écriture." >&2; exit 1; }
adb shell dumpsys meminfo "$PAQUET_APPLI" > "$BASE.txt" || true

echo
echo "Relevé : $BASE.csv"
awk -F, -v budget="$BUDGET_KO" '
    NR > 1 {
        if ($2 !~ /^[0-9]+$/ || $2 + 0 <= 0) {
            invalid = 1
        } else if ($2 + 0 > max) {
            max = $2 + 0
            etape = $1
        }
    }
    END {
        if (invalid || max == 0) {
            print "Relevé PSS absent ou invalide." > "/dev/stderr"
            exit 1
        }
        printf "PSS max : %d Kio (%.1f Mio), étape %s. Plafond : %d Kio (%.0f Mio).\n", max, max / 1024, etape, budget, budget / 1024
        if (max > budget) {
            print "Plafond PSS dépassé." > "/dev/stderr"
            exit 1
        }
    }
' "$BASE.csv"

if grep -q "^OK (" "$SORTIE" && [[ "$STATUT" -eq 0 ]]; then
    echo "Test : OK"
else
    echo "Test : ÉCHEC (voir la sortie ci-dessus)" >&2
    exit 1
fi
