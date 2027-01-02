#!/usr/bin/env bash
# Génère les captures localisées sans toucher aux séries éditoriales anglaise et française.
set -euo pipefail
cd "$(dirname "$0")/.."
export ESQUISSE_PLAY_CAPTURES=all
./gradlew --no-daemon --max-workers=1 :app:recordPaparazziDebug --tests '*PlayListingTest'
prefix=app/src/test/snapshots/images/fr.pilmil.esquisse.screenshots_PlayListingTest_captures
mkdir -p app/build/captures-play
for tag in de-DE es-ES id it-IT ja-JP ko-KR nl-NL pl-PL pt-BR uk zh-CN zh-TW; do
    for device in phoneScreenshots tenInchScreenshots; do
        dir="fastlane/metadata/android/$tag/images/$device"
        mkdir -p "$dir"
        count=3
        if [[ "$device" == tenInchScreenshots ]]; then count=4; fi
        for ((index=1; index<=count; index++)); do
            src="${prefix}_${tag,,}_${device,,}_$index.png"
            convert "$src" -alpha off -strip "PNG24:$dir/$index.png"
            mv "$src" app/build/captures-play/
        done
    done
done
python3 scripts/verifier-fiches-play.py
