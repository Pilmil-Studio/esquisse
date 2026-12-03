#!/usr/bin/env bash
# Mesure de la fluidité du trait sur la tablette branchée : installe l'APK « mesure », capture 40 s de trace Perfetto
# pendant que vous dessinez, range la trace dans bancs/fluidite/ et lance l'analyse.
# Aucune compilation : l'APK est l'artefact « esquisse-mesure-apk » de la CI.
# Jamais de désinstallation, d'effacement de données ni de gestes simulés (adb input) : seules `adb install -r`
# (identifiant distinct .mesure : les données de l'appli normale ne sont pas touchées) et la capture Perfetto servent.
set -euo pipefail

PAQUET="fr.esquisse.app.mesure"
DUREE_S=40
DISTANT="/data/misc/perfetto-traces/esquisse-mesure.pftrace"

aide() {
    cat <<AIDE
Usage : $(basename "$0") <app-mesure.apk>

Installe l'APK de la variante « mesure » ($PAQUET) avec adb install -r, puis lance une capture Perfetto de ${DUREE_S} s
(atrace : gfx view input sched freq ; application $PAQUET). Pendant la capture, dessinez dans l'appli « Esquisse mesure » :
traits lents et réguliers, traits rapides, un long trait d'une seconde ou plus, un geste à deux doigts. La trace est
copiée dans bancs/fluidite/<date>-<heure>-<modele>.pftrace, puis analysée (python3 -I scripts/analyse-trait.py ; pip install perfetto).

Prérequis : une seule tablette connectée en adb (sinon : export ANDROID_SERIAL=<série>), appli « mesure » ouverte au premier plan
sur une feuille avant le départ de la capture. APK : artefact « esquisse-mesure-apk » du dernier run de la CI.
AIDE
}

if [[ "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
    aide
    exit 0
fi
if [[ $# -ne 1 ]]; then
    aide >&2
    exit 2
fi
APK="$1"
[[ -f "$APK" ]] || { echo "APK introuvable : $APK" >&2; exit 1; }

DEPOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$DEPOT/bancs/fluidite"

# Un seul appareil, modèle affiché.
NB=$(adb devices | awk 'NR > 1 && $2 == "device"' | wc -l)
if [[ "$NB" -ne 1 && -z "${ANDROID_SERIAL:-}" ]]; then
    echo "Il faut exactement un appareil connecté (trouvé : $NB). Sinon, définir ANDROID_SERIAL." >&2
    exit 1
fi
MODELE=$(adb shell getprop ro.product.model | tr -d '\r' | tr -c 'A-Za-z0-9\n' '-' | sed 's/-*$//')
echo "Appareil : $(adb shell getprop ro.product.manufacturer | tr -d '\r') $(adb shell getprop ro.product.model | tr -d '\r') (Android $(adb shell getprop ro.build.version.release | tr -d '\r'))"

echo "Installation de la variante mesure (adb install -r)..."
adb install -r "$APK"

CONFIG=$(mktemp)
trap 'rm -f "$CONFIG"' EXIT
cat > "$CONFIG" <<CFG
buffers { size_kb: 65536 fill_policy: RING_BUFFER }
buffers { size_kb: 4096 fill_policy: RING_BUFFER }
data_sources {
  config {
    name: "linux.ftrace"
    target_buffer: 0
    ftrace_config {
      ftrace_events: "sched/sched_switch"
      ftrace_events: "sched/sched_waking"
      ftrace_events: "power/cpu_frequency"
      ftrace_events: "power/cpu_idle"
      atrace_categories: "gfx"
      atrace_categories: "view"
      atrace_categories: "input"
      atrace_categories: "sched"
      atrace_categories: "freq"
      atrace_apps: "$PAQUET"
    }
  }
}
data_sources {
  config {
    name: "linux.process_stats"
    target_buffer: 1
    process_stats_config { scan_all_processes_on_start: true }
  }
}
duration_ms: $((DUREE_S * 1000))
CFG

echo
echo "Ouvrez l'appli « Esquisse mesure » sur une feuille, puis appuyez sur Entrée : la capture dure ${DUREE_S} s."
read -r _
echo "GO : dessinez maintenant pendant ${DUREE_S} s (traits lents, rapides, un long trait, un geste à deux doigts)."
adb shell perfetto -c - --txt -o "$DISTANT" < "$CONFIG"

mkdir -p "$DEST"
BASE="$DEST/$(date +%Y-%m-%d-%H%M%S)-$MODELE"
SORTIE="$BASE.pftrace"
adb pull "$DISTANT" "$SORTIE"
adb shell rm -f "$DISTANT"
[[ -s "$SORTIE" ]] || { echo "Trace vide ou absente : $SORTIE" >&2; exit 1; }
echo "Trace : $SORTIE"
echo

python3 -I "$DEPOT/scripts/analyse-trait.py" "$SORTIE" --paquet "$PAQUET"
