package android.widget;
/** JVM stand-in (not the Android SDK): collects children, ignores layout. */
public class LinearLayout extends android.view.View {
    public static final int VERTICAL = 1;
    public final java.util.ArrayList<android.view.View> kids = new java.util.ArrayList<>();
    public LinearLayout(Object ctx) { }
    public void setOrientation(int o) { }
    public void addView(android.view.View v) { kids.add(v); }
}
