import android.accessibilityservice.AccessibilityServiceInfo;
import android.app.UiAutomation;
import android.graphics.Rect;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityWindowInfo;
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.PrintStream;

/**
 * Sonde lancée par app_process sur l'appareil. Reste connectée à UiAutomation : lire l'écran prend quelques dizaines
 * de millisecondes (2 s avec « uiautomator dump »), et les gestes à plusieurs doigts deviennent possibles.
 * Une commande par ligne sur l'entrée standard, une réponse par ligne : « arbre », « geste … », « texte … ».
 */
public class Sonde {
    static UiAutomation ui;

    public static void main(String[] args) throws Exception {
        PrintStream sortie = new PrintStream(System.out, true, "UTF-8");
        Class<?> c = Class.forName("com.android.uiautomator.core.UiAutomationShellWrapper");
        Object enveloppe = c.getConstructor().newInstance();
        c.getMethod("connect").invoke(enveloppe);
        java.lang.reflect.Field f = c.getDeclaredField("mUiAutomation");
        f.setAccessible(true);
        ui = (UiAutomation) f.get(enveloppe);
        AccessibilityServiceInfo info = ui.getServiceInfo();
        info.flags |= AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;
        ui.setServiceInfo(info);
        sortie.println("PRET");
        BufferedReader entree = new BufferedReader(new InputStreamReader(System.in, "UTF-8"));
        for (String l; (l = entree.readLine()) != null && !l.equals("fin"); ) {
            try {
                if (l.equals("arbre")) sortie.println(arbre());
                else if (l.startsWith("geste ")) sortie.println(geste(l.substring(6).split(" ")));
                else if (l.startsWith("texte ")) sortie.println(texte(l.substring(6)));
                else sortie.println("ERREUR commande");
            } catch (Throwable t) {
                sortie.println("ERREUR " + t.toString().replace('\n', ' '));
            }
        }
        c.getMethod("disconnect").invoke(enveloppe);
        System.exit(0);
    }

    static void vider() {
        try {
            UiAutomation.class.getMethod("clearCache").invoke(ui);
        } catch (Exception avantApi34) {
            // Sans cette méthode, le cache suit les événements d'accessibilité.
        }
    }

    static String arbre() {
        vider();
        StringBuilder b = new StringBuilder("<hierarchy>");
        for (AccessibilityWindowInfo w : ui.getWindows()) {
            if (w.getType() == AccessibilityWindowInfo.TYPE_SYSTEM) continue;
            AccessibilityNodeInfo r = w.getRoot();
            if (r != null) noeud(b, r, w.getType() == AccessibilityWindowInfo.TYPE_INPUT_METHOD);
        }
        return b.append("</hierarchy>").toString();
    }

    static void noeud(StringBuilder b, AccessibilityNodeInfo n, boolean clavier) {
        if (!n.isVisibleToUser()) return;
        Rect r = new Rect();
        n.getBoundsInScreen(r);
        b.append("<node");
        attribut(b, "text", n.getText());
        attribut(b, "content-desc", n.getContentDescription());
        attribut(b, "state", n.getStateDescription());
        attribut(b, "class", n.getClassName());
        attribut(b, "package", clavier ? "clavier" : n.getPackageName());
        attribut(b, "resource-id", n.getViewIdResourceName());
        attribut(b, "clickable", "" + n.isClickable());
        attribut(b, "enabled", "" + n.isEnabled());
        attribut(b, "checkable", "" + n.isCheckable());
        attribut(b, "checked", "" + n.isChecked());
        attribut(b, "selected", "" + n.isSelected());
        attribut(b, "scrollable", "" + n.isScrollable());
        attribut(b, "bounds", "[" + r.left + "," + r.top + "][" + r.right + "," + r.bottom + "]");
        AccessibilityNodeInfo.RangeInfo p = n.getRangeInfo();
        if (p != null) attribut(b, "valeur", p.getCurrent() + " " + p.getMin() + " " + p.getMax());
        b.append(">");
        for (int i = 0; i < n.getChildCount(); i++) {
            AccessibilityNodeInfo e = n.getChild(i);
            if (e != null) noeud(b, e, clavier);
        }
        b.append("</node>");
    }

    static void attribut(StringBuilder b, String nom, CharSequence v) {
        if (v == null || v.length() == 0) return;
        b.append(' ').append(nom).append("=\"");
        for (int i = 0; i < v.length(); i++) {
            char c = v.charAt(i);
            if (c == '&' || c == '<' || c == '"' || c < 32) b.append("&#").append(c < 32 && c != 10 && c != 9 ? 32 : (int) c).append(';');
            else if (Character.isSurrogate(c) || c >= 0xFFFE) b.append('?');
            else b.append(c);
        }
        b.append('"');
    }

    static String texte(String v) {
        vider();
        for (AccessibilityWindowInfo w : ui.getWindows()) {
            AccessibilityNodeInfo r = w.getRoot();
            AccessibilityNodeInfo n = r == null ? null : r.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
            if (n != null && n.isEditable()) {
                Bundle a = new Bundle();
                a.putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, v);
                return n.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, a) ? "OK" : "ERREUR saisie refusée";
            }
        }
        return "ERREUR aucun champ actif";
    }

    /** geste durée(ms) maintien(ms) doigt… ; un doigt est une ligne brisée « x,y;x,y ». */
    static String geste(String[] a) throws Exception {
        long duree = Long.parseLong(a[0]), maintien = Long.parseLong(a[1]);
        int n = a.length - 2;
        float[][][] pts = new float[n][][];
        MotionEvent.PointerProperties[] pp = new MotionEvent.PointerProperties[n];
        for (int i = 0; i < n; i++) {
            String[] s = a[i + 2].split(";");
            pts[i] = new float[s.length][];
            for (int j = 0; j < s.length; j++) {
                String[] xy = s[j].split(",");
                pts[i][j] = new float[] {Float.parseFloat(xy[0]), Float.parseFloat(xy[1])};
            }
            pp[i] = new MotionEvent.PointerProperties();
            pp[i].id = i;
            pp[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
        }
        long t0 = SystemClock.uptimeMillis();
        for (int i = 0; i < n; i++)
            envoyer(t0, i == 0 ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_POINTER_DOWN | i << 8, i + 1, pp, pts, 0);
        long t;
        while ((t = SystemClock.uptimeMillis() - t0) < duree) {
            envoyer(t0, MotionEvent.ACTION_MOVE, n, pp, pts, t / (float) duree);
            SystemClock.sleep(8);
        }
        envoyer(t0, MotionEvent.ACTION_MOVE, n, pp, pts, 1);
        SystemClock.sleep(maintien);
        for (int i = n - 1; i >= 0; i--)
            envoyer(t0, i == 0 ? MotionEvent.ACTION_UP : MotionEvent.ACTION_POINTER_UP | i << 8, i + 1, pp, pts, 1);
        return "OK";
    }

    static void envoyer(long t0, int action, int n, MotionEvent.PointerProperties[] pp, float[][][] pts, float f) {
        MotionEvent.PointerCoords[] pc = new MotionEvent.PointerCoords[n];
        for (int i = 0; i < n; i++) {
            float p = f * (pts[i].length - 1);
            int k = Math.min((int) p, pts[i].length - 1), s = Math.min(k + 1, pts[i].length - 1);
            pc[i] = new MotionEvent.PointerCoords();
            pc[i].x = pts[i][k][0] + (pts[i][s][0] - pts[i][k][0]) * (p - k);
            pc[i].y = pts[i][k][1] + (pts[i][s][1] - pts[i][k][1]) * (p - k);
            pc[i].pressure = 1;
            pc[i].size = 1;
        }
        MotionEvent e = MotionEvent.obtain(t0, SystemClock.uptimeMillis(), action, n, pp, pc, 0, 0, 1, 1, 0, 0,
            InputDevice.SOURCE_TOUCHSCREEN, 0);
        ui.injectInputEvent(e, true);
        e.recycle();
    }
}
