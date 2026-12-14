package android.widget;
/** JVM stand-in (not the Android SDK): the checked id only. */
public class RadioGroup extends android.view.View {
    private int id; public void check(int i) { id = i; } public int getCheckedRadioButtonId() { return id; }
}
