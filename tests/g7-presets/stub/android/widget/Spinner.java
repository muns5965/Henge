package android.widget;
/** JVM stand-in (not the Android SDK): the selected position only. */
public class Spinner extends android.view.View {
    private int sel; public void setSelection(int i) { sel = i; } public int getSelectedItemPosition() { return sel; }
}
