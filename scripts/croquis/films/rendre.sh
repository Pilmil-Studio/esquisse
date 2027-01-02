#!/usr/bin/env bash
# Usage : rendre.sh /chemin/vers/video-shotcraft /chemin/vers/croquis
set -euo pipefail
skill=$(realpath "${1:?Dossier Video Shotcraft requis}")
moteur=$(realpath "${2:?Exécutable croquis requis}")
ici=$(cd "$(dirname "$0")" && pwd)
racine=$(cd "$ici/../../.." && pwd)
sortie="$racine/docs/marketing/videos"
travail=$(mktemp -d)
echo "Projet de montage dans $travail"
cd "$travail"
cp "$ici"/{index.tsx,package.json,package-lock.json} .
cp "$skill/assets/lib/FlashCut.tsx" .
mkdir -p public "$sortie"
cp "$racine"/docs/fonts/*.woff2 "$racine"/docs/icone-128.png "$ici/foley.wav" public/
cp "$racine"/docs/marketing/captures/tablette/fr/*.png public/
for dessin in olivier paysage; do
    mkdir "public/$dessin" "doc-$dessin"
    python3 -B "$ici/../$dessin.py" > "$dessin.traits"
    ESQUISSE_FRAMES="$travail/public/$dessin" "$moteur" "$dessin.traits" "$travail/doc-$dessin" "$travail/public/$dessin/final.png"
done
npm ci --no-audit --no-fund
npx remotion bundle index.tsx --out-dir=build
for film in Olivier Relief Atelier; do
    npx remotion render build "$film" "$travail/$film.mp4" --browser-executable="${CHROMIUM:-/usr/bin/chromium}" \
        --chrome-mode=chrome-for-testing --concurrency=3 --codec=h264 --crf=16 --pixel-format=yuv420p
    ffmpeg -v error -y -i "$travail/$film.mp4" -vf 'scale=in_range=full:out_range=tv,format=yuv420p' \
        -c:v libx264 -threads 3 -crf 20 -preset fast -af "loudnorm=I=-23:TP=-2:LRA=8" -ar 48000 -c:a aac -b:a 192k -movflags +faststart "$sortie/$film.mp4"
done
