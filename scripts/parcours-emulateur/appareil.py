"""Pilotage d'Esquisse sur l'émulateur : adb et la sonde UiAutomation, bibliothèque standard seulement."""

import hashlib
import os
import re
import select
import struct
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
from pathlib import Path

PAQUET = "fr.esquisse.app"
ACTIVITE = "fr.esquisse.app/fr.pilmil.esquisse.MainActivity"
RACINE = Path(__file__).resolve().parents[2]


class Echec(AssertionError):
    """Comportement de l'appli différent de celui attendu."""


class Noeud:
    def __init__(self, el, parent=None):
        self.parent = parent
        self.texte = el.get("text", "")
        self.desc = el.get("content-desc", "")
        self.classe = el.get("class", "").rsplit(".", 1)[-1]
        self.ident = el.get("resource-id", "")
        self.paquet = el.get("package", "")
        self.clic = el.get("clickable") == "true"
        self.actif = el.get("enabled") == "true"
        self.coche = el.get("checked") == "true" or el.get("selected") == "true"
        self.etat = el.get("state", "")
        self.valeur = [float(v) for v in el.get("valeur", "").split()]
        self.cochable = el.get("checkable") == "true"
        self.defile = el.get("scrollable") == "true"
        self.x0, self.y0, self.x1, self.y1 = map(int, re.findall(r"-?\d+", el.get("bounds", "[0,0][0,0]")))
        self.enfants = [Noeud(e, self) for e in el]

    @property
    def centre(self):
        return (self.x0 + self.x1) // 2, (self.y0 + self.y1) // 2

    @property
    def largeur(self):
        return max(0, self.x1 - self.x0)

    @property
    def hauteur(self):
        return max(0, self.y1 - self.y0)

    def parcourir(self):
        yield self
        for e in self.enfants:
            yield from e.parcourir()

    def cible(self):
        """Ancêtre qui porte le clic et l'état (Compose place souvent le texte dans un enfant)."""
        n = self
        while n and not (n.clic or n.cochable):
            n = n.parent
        return n or self


class Image:
    """Capture brute RGBA."""

    def __init__(self, brut):
        self.l, self.h = struct.unpack("<II", brut[:8])
        self.px = memoryview(brut)[len(brut) - self.l * self.h * 4:]

    def point(self, x, y):
        i = (y * self.l + x) * 4
        return tuple(self.px[i:i + 3])

    def zone(self, x0, y0, x1, y1):
        return b"".join(bytes(self.px[(y * self.l + x0) * 4:(y * self.l + x1) * 4]) for y in range(y0, y1))

    def differences(self, autre, zone=None, seuil=12, pas=2):
        """Compare deux captures dans zone=(x0, y0, x1, y1). Retourne (modifies, total, ratio)."""
        if zone is None:
            x0, y0, x1, y1 = 0, 0, min(self.l, autre.l), min(self.h, autre.h)
        else:
            x0, y0, x1, y1 = zone
            x0, y0 = max(0, x0), max(0, y0)
            x1, y1 = min(self.l, autre.l, x1), min(self.h, autre.h, y1)
        px1, px2 = self.px, autre.px
        l1, l2 = self.l, autre.l
        modifies = 0
        total = 0
        for y in range(y0, y1, pas):
            r1 = y * l1 * 4
            r2 = y * l2 * 4
            for x in range(x0, x1, pas):
                i1 = r1 + x * 4
                i2 = r2 + x * 4
                total += 1
                if (
                    abs(px1[i1] - px2[i2]) > seuil
                    or abs(px1[i1 + 1] - px2[i2 + 1]) > seuil
                    or abs(px1[i1 + 2] - px2[i2 + 2]) > seuil
                ):
                    modifies += 1
        return modifies, total, (modifies / total if total else 0.0)


class Appareil:
    def __init__(self, serie=None):
        self.base = ["adb"] + (["-s", serie] if serie else [])
        self.textes = {}
        for el in ET.parse(RACINE / "app/src/main/res/values/strings.xml").getroot().iter("string"):
            brut = "".join(el.itertext())
            self.textes[el.get("name")] = re.sub(r"\\(.)", lambda m: {"n": "\n"}.get(m[1], m[1]), brut).strip('"')
        self.sonde = None
        self.jar = None
        self._taille = None

    def t(self, cle_ou_texte):
        """Résout une clé strings.xml si elle existe, sinon renvoie le texte tel quel."""
        return self.textes.get(cle_ou_texte, cle_ou_texte)

    # --- adb ---
    def adb(self, *args, delai=60):
        return subprocess.run(self.base + list(args), capture_output=True, timeout=delai).stdout

    def sh(self, cmd, delai=60):
        return self.adb("shell", cmd, delai=delai).decode("utf-8", "replace").strip()

    def prive(self, cmd):
        """Commande dans les données privées de l'appli (APK débogable)."""
        return self.sh(f"run-as {PAQUET} sh -c '{cmd}'")

    def lire_prive(self, chemin):
        return self.adb("exec-out", f"run-as {PAQUET} cat {chemin}")

    def taille_ecran(self, rafraichir=False):
        if self._taille is None or rafraichir:
            sortie = self.sh("wm size")
            m = re.findall(r"(\d+)x(\d+)", sortie)
            self._taille = (int(m[-1][0]), int(m[-1][1])) if m else (1200, 1920)
        return self._taille

    def installer(self, apk):
        r = subprocess.run(self.base + ["install", "-r", "-g", str(apk)], capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            raise Echec(f"installation APK échouée : {r.stderr.strip() or r.stdout.strip()}")

    def reinitialiser(self, effacer=True):
        """Remet l'écran, la police et l'appli dans un état propre puis lance MainActivity."""
        self.sh("cmd statusbar collapse")
        self.sh("settings put system font_scale 1.0")
        self.sh("settings put system user_rotation 0")
        self.sh("wm size reset")
        self._taille = None
        self.sh("logcat -c")
        if effacer:
            self.sh(f"pm clear {PAQUET}")
        else:
            self.sh(f"am force-stop {PAQUET}")
        self.sh(f"am start -W -n {ACTIVITE}")

    def relancer(self):
        self.sh(f"am force-stop {PAQUET}")
        self.sh("logcat -c")
        self.sh(f"am start -W -n {ACTIVITE}")

    # --- sonde ---
    def connecter(self):
        source = Path(__file__).with_name("Sonde.java")
        distant = f"/data/local/tmp/esquisse-sonde-{hashlib.sha1(source.read_bytes()).hexdigest()[:10]}.jar"
        if distant not in self.sh(f"ls {distant}").splitlines():
            sdk = Path(os.environ.get("ANDROID_HOME") or os.environ["ANDROID_SDK_ROOT"])
            android = sorted(sdk.glob("platforms/android-*/android.jar"))[-1]
            d8 = sorted(sdk.glob("build-tools/*/d8"))[-1]
            with tempfile.TemporaryDirectory() as d:
                subprocess.run(["javac", "-encoding", "UTF-8", "-nowarn", "--release", "11", "-cp", android, "-d", d,
                                source], check=True, stderr=subprocess.DEVNULL)
                subprocess.run([d8, "--min-api", "29", "--lib", android, "--output", f"{d}/sonde.jar",
                                *Path(d).glob("*.class")], check=True)
                self.adb("push", f"{d}/sonde.jar", distant)
        self.jar = distant
        self._ouvrir()

    def _ouvrir(self):
        self.sh("pkill -f 'Sonde' 2>/dev/null || true")
        self.sonde = subprocess.Popen(
            self.base + ["shell", "-T", f"CLASSPATH=/system/framework/uiautomator.jar:{self.jar} "
                         "exec app_process / Sonde"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        if self._ligne(15) != "PRET":
            raise RuntimeError("sonde injoignable : un autre outil (Maestro, uiautomator) tient peut-être la connexion")

    def deconnecter(self):
        if self.sonde:
            try:
                self.sonde.stdin.write(b"fin\n")
                self.sonde.stdin.flush()
                self.sonde.wait(timeout=3)
            except Exception:
                self.sonde.kill()
                self.sonde.wait()
            self.sonde = None

    def _ligne(self, delai):
        if not select.select([self.sonde.stdout], [], [], delai)[0]:
            return "ERREUR délai dépassé"
        return self.sonde.stdout.readline().decode("utf-8", "replace").rstrip("\n")

    def demander(self, commande, delai=20):
        self.sonde.stdin.write((commande + "\n").encode())
        self.sonde.stdin.flush()
        r = self._ligne(delai)
        if r.startswith("ERREUR") or not r:
            raise Echec(f"sonde, {commande[:60]} : {r or 'connexion perdue'}")
        return r

    # --- lecture de l'écran ---
    def arbre(self):
        return Noeud(ET.fromstring(self.demander("arbre")))

    def image(self):
        return Image(self.adb("exec-out", "screencap"))

    def capture(self, chemin):
        Path(chemin).parent.mkdir(parents=True, exist_ok=True)
        Path(chemin).write_bytes(self.adb("exec-out", "screencap -p"))

    def resume_ecran(self, racine=None):
        """Résumé compact des éléments visibles, utile dans les messages d'échec."""
        r = racine or self.arbre()
        vus = []
        for n in r.parcourir():
            if n.paquet == "clavier":
                continue
            etiquette = n.texte or (f"«{n.desc}»" if n.desc else "")
            if etiquette and etiquette not in vus:
                vus.append(etiquette)
        return " | ".join(vus[:30])

    # --- recherche et attente ---
    def _correspond(self, noeud, cible, contient=False, par="tout", dans_zone=None):
        if noeud.paquet == "clavier":
            return False
        if dans_zone is not None:
            zx0, zy0, zx1, zy1 = dans_zone
            cx, cy = noeud.centre
            if not (zx0 <= cx <= zx1 and zy0 <= cy <= zy1):
                return False
        texte_cible = self.t(cible)
        ch_texte = noeud.texte if par in ("tout", "texte") else ""
        ch_desc = noeud.desc if par in ("tout", "desc") else ""
        if contient:
            return (bool(ch_texte) and texte_cible in ch_texte) or (bool(ch_desc) and texte_cible in ch_desc)
        return (par in ("tout", "texte") and texte_cible == noeud.texte) or (
            par in ("tout", "desc") and texte_cible == noeud.desc
        )

    def trouver(self, cible, racine=None, contient=False, index=0, actif_seulement=False, par="tout", dans_zone=None):
        r = racine or self.arbre()
        correspondances = []
        for n in r.parcourir():
            if self._correspond(n, cible, contient=contient, par=par, dans_zone=dans_zone):
                if actif_seulement and not (n.actif and n.cible().actif):
                    continue
                correspondances.append(n)
        return correspondances[index] if len(correspondances) > index else None

    def attendre(self, predicat, delai=8.0, intervalle=0.15, description=""):
        fin = time.monotonic() + delai
        dernier = None
        while True:
            dernier = self.arbre()
            resultat = predicat(dernier)
            if resultat:
                return resultat
            if time.monotonic() >= fin:
                self.verifier_vivant()
                raise Echec(f"attente expirée ({delai:.1f}s) : {description or 'condition'} ; écran=[{self.resume_ecran(dernier)}]")
            time.sleep(intervalle)

    def attendre_element(self, cible, delai=8.0, contient=False, index=0, actif_seulement=False, par="tout", dans_zone=None):
        return self.attendre(
            lambda r: self.trouver(
                cible, racine=r, contient=contient, index=index,
                actif_seulement=actif_seulement, par=par, dans_zone=dans_zone,
            ),
            delai=delai,
            description=f"élément « {self.t(cible)} »",
        )

    def attendre_disparition(self, cible, delai=6.0, contient=False, par="tout"):
        return self.attendre(
            lambda r: self.trouver(cible, racine=r, contient=contient, par=par) is None,
            delai=delai,
            description=f"disparition de « {self.t(cible)} »",
        )

    def taper(self, cible, delai=8.0, contient=False, index=0, maintien=0, pause=0.25, par="tout", dans_zone=None):
        n = self.attendre_element(cible, delai=delai, contient=contient, index=index, par=par, dans_zone=dans_zone)
        self.toucher(*n.centre, maintien=maintien)
        if pause:
            time.sleep(pause)
        return n

    def taper_si_present(self, cible, contient=False, index=0, pause=0.25, par="tout", dans_zone=None):
        n = self.trouver(cible, contient=contient, index=index, par=par, dans_zone=dans_zone)
        if n is None:
            return False
        self.toucher(*n.centre)
        if pause:
            time.sleep(pause)
        return True

    def saisir(self, texte):
        try:
            self.demander("texte " + texte)
        except Echec:
            echappe = texte.replace(" ", "%s")
            self.sh(f"input text '{echappe}'")

    def retour(self, pause=0.35):
        self.sh("input keyevent 4")
        if pause:
            time.sleep(pause)

    # --- gestes ---
    def geste(self, *doigts, duree=60, maintien=0):
        """Chaque doigt est une liste de points (x, y) ; tous partent et arrivent ensemble."""
        lignes = [";".join(f"{x:.1f},{y:.1f}" for x, y in d) for d in doigts]
        self.demander(f"geste {duree} {maintien} " + " ".join(lignes), delai=20 + (duree + maintien) / 1000)

    def toucher(self, x, y, maintien=0):
        self.geste([(x, y)], duree=30, maintien=maintien)

    def glisser(self, x0, y0, x1, y1, duree=250, maintien=0):
        self.geste([(x0, y0), (x1, y1)], duree=duree, maintien=maintien)

    def taper_multi(self, points, duree=40):
        self.geste(*[[p] for p in points], duree=duree)

    def pincer(self, cx, cy, r0, r1, duree=300):
        self.geste([(cx - r0, cy), (cx - r1, cy)], [(cx + r0, cy), (cx + r1, cy)], duree=duree)

    def defiler_jusqua(self, cible, zone=None, max_essais=6, contient=False, vers_le_bas=True):
        """Fait défiler dans zone=(x0, y0, x1, y1) (ou le plus grand conteneur défilant) jusqu'à voir cible."""
        for _ in range(max_essais):
            r = self.arbre()
            n = self.trouver(cible, racine=r, contient=contient)
            if n is not None:
                return n
            if zone is None:
                defilants = [
                    x for x in r.parcourir()
                    if x.defile and x.paquet != "clavier" and x.hauteur > 120 and x.largeur > 120
                ]
                if defilants:
                    best = max(defilants, key=lambda x: x.largeur * x.hauteur)
                    x0, y0, x1, y1 = best.x0, best.y0, best.x1, best.y1
                else:
                    l, h = self.taille_ecran()
                    x0, y0, x1, y1 = int(l * 0.2), int(h * 0.25), int(l * 0.8), int(h * 0.75)
            else:
                x0, y0, x1, y1 = zone
            xm = (x0 + x1) // 2
            ya = int(y0 + (y1 - y0) * (0.78 if vers_le_bas else 0.22))
            yb = int(y0 + (y1 - y0) * (0.22 if vers_le_bas else 0.78))
            self.glisser(xm, ya, xm, yb, duree=280)
            time.sleep(0.3)
        n = self.trouver(cible, contient=contient)
        if n is None:
            self.verifier_vivant()
            raise Echec(f"élément « {self.t(cible)} » introuvable après défilement ; écran=[{self.resume_ecran()}]")
        return n

    # --- santé de l'application ---
    def verifier_vivant(self):
        crash = self.sh("logcat -d -b crash")
        if PAQUET in crash or "FATAL EXCEPTION" in crash or "VerifyError" in crash:
            extrait = "\n".join(crash.splitlines()[-12:])
            raise Echec(f"plantage détecté dans logcat :\n{extrait}")
        pid = self.sh(f"pidof {PAQUET}")
        if not pid:
            raise Echec(f"le processus {PAQUET} n'est plus actif")
