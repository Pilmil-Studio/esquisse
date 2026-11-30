# Publier une version d'Esquisse

La compilation et la signature de l'APK se font sur GitHub Actions (`.github/workflows/release.yml`) : rien n'est compilé sur le poste, et la clé de signature n'est jamais dans le dépôt.

## Une fois : déposer la clé de signature dans les secrets du dépôt

À faire par la personne qui détient la clé (le mot de passe ne doit jamais apparaître dans un fichier ni dans l'historique du terminal partagé) :

1. Si aucune clé n'existe encore, en créer une (validité longue : c'est elle qui permet les mises à jour) :
   `keytool -genkeypair -v -keystore esquisse-release.jks -alias esquisse -keyalg RSA -keysize 4096 -validity 10000`
2. La conserver hors du dépôt, avec une copie de sauvegarde chiffrée : sans elle, plus aucune mise à jour n'est possible.
3. Déposer les secrets (chaque commande demande la valeur de façon masquée) :
   - `base64 -w0 esquisse-release.jks | gh secret set RELEASE_KEYSTORE_BASE64 -R Pilmil-Studio/esquisse`
   - `gh secret set RELEASE_STORE_PASSWORD -R Pilmil-Studio/esquisse`
   - `gh secret set RELEASE_KEY_ALIAS -R Pilmil-Studio/esquisse` (ex. `esquisse`)
   - `gh secret set RELEASE_KEY_PASSWORD -R Pilmil-Studio/esquisse` (seulement s'il diffère de celui du keystore)

## À chaque version

1. Choisir le numéro `X.Y.Z` ; le code de version est calculé automatiquement (`X×10000 + Y×100 + Z`) et doit toujours augmenter.
2. Étiqueter le commit voulu et pousser l'étiquette :
   `git tag -a v0.1.0 -m "Esquisse 0.1.0"` puis `git push origin v0.1.0`
3. GitHub compile, lance les tests unitaires, vérifie la signature et l'absence de permission réseau, puis crée une release (marquée « préversion ») avec `Esquisse-X.Y.Z.apk` et son empreinte `.sha256`.
4. Relire les notes générées, retirer la mention « préversion » quand la version est validée sur appareil.

Pour republier une étiquette existante : onglet Actions → Release → « Run workflow » avec l'étiquette.
