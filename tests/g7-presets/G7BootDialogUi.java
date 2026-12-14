package dev.muns.hengeprobe;

import android.widget.LinearLayout;
import android.view.View;
import java.util.LinkedHashMap;
import java.util.Map;

/** JVM stand-in for the real layout helper (which needs the Android SDK): only records which listener belongs to which preset name. */
final class G7BootDialogUi {
    static final Map<String, View.OnClickListener> PRESETS = new LinkedHashMap<>();
    static LinearLayout presetCard(Object c, LinearLayout group, String name, String desc, View.OnClickListener l) { PRESETS.put(name, l); return new LinearLayout(c); }
}
