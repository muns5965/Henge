package dev.muns.hengeprobe;

import android.content.Context;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Layout helper of the boot-settings dialog. It only re-arranges views the activity already built: every option keeps its own
 * CheckBox object (so the start handler still reads the same objects), the long label is split at its first " (" into a short
 * name and a detail text shown behind an info mark, and the options are grouped under headers (advanced groups folded by default).
 * No option is added, removed or given another default here.
 */
final class G7BootDialogUi {
    static final int OK_GREEN = 0xFF1B6E2D, TINT = 0x221B6E2D;

    /** One group: header (tap to fold/unfold) + body. */
    static final class Group {
        final String title; final boolean advanced; final LinearLayout body; final TextView header; final List<CheckBox> boxes = new ArrayList<>();
        boolean open;
        Group(Context c, String title, boolean open, boolean advanced) {
            this.title = title; this.open = open; this.advanced = advanced;
            body = new LinearLayout(c); body.setOrientation(LinearLayout.VERTICAL);
            header = new TextView(c); header.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); header.setTypeface(null, Typeface.BOLD);
            int p = (int) (8 * c.getResources().getDisplayMetrics().density); header.setPadding(0, p, 0, p);
            header.setOnClickListener(v -> { this.open = !this.open; refreshHeader(); });
            refreshHeader();
        }
        int selected() { int n = 0; for (CheckBox b : boxes) if (b.isChecked()) n++; return n; }
        void refreshHeader() {
            int n = selected();
            header.setText((open ? "▼ " : "▶ ") + title + (n > 0 ? "  (선택 " + n + "개)" : ""));
            header.setTextColor(n > 0 ? OK_GREEN : 0xFF222222);
            body.setVisibility(open ? View.VISIBLE : View.GONE);
        }
    }

    /** Short name of a long label: the text before the first " (" ; detail = the rest without the outer brackets (may be empty). */
    static String shortName(String full) { int i = full.indexOf(" ("); return i > 0 ? full.substring(0, i) : full; }
    static String detail(String full) {
        int i = full.indexOf(" ("); if (i <= 0) return "";
        String d = full.substring(i + 2); if (d.endsWith(")")) d = d.substring(0, d.length() - 1); return d;
    }

    /** Moves one checkbox into a row: [checkbox (short name)] [ⓘ], and a hidden detail text under it. Returns the row. */
    static LinearLayout optionRow(Context c, CheckBox cb) {
        String full = cb.getText().toString(), det = detail(full);
        cb.setText(shortName(full)); cb.setTag(full);
        LinearLayout col = new LinearLayout(c); col.setOrientation(LinearLayout.VERTICAL);
        LinearLayout line = new LinearLayout(c); line.setOrientation(LinearLayout.HORIZONTAL); line.setGravity(android.view.Gravity.CENTER_VERTICAL);
        line.addView(cb, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        if (!det.isEmpty()) {
            final TextView dt = new TextView(c); dt.setText(det); dt.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); dt.setTextColor(0xFF555555); dt.setVisibility(View.GONE);
            int p = (int) (4 * c.getResources().getDisplayMetrics().density); dt.setPadding(p * 8, 0, p, p);
            TextView info = new TextView(c); info.setText("ⓘ"); info.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20); info.setPadding(p * 3, p, p * 3, p); info.setTextColor(0xFF1565C0);
            info.setOnClickListener(v -> dt.setVisibility(dt.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE));
            line.addView(info);
            col.addView(line); col.addView(dt);
        } else col.addView(line);
        col.setTag(cb);
        return col;
    }

    /** Colour + bold for a checked option (the checkmark alone is easy to miss). */
    static void paint(CheckBox cb) {
        View p1 = (View) cb.getParent(), row = p1 == null ? null : (View) p1.getParent();
        if (row != null && row.getTag() != cb) row = null;   // only an option row made by optionRow() is tinted, never a wider layout
        boolean on = cb.isChecked();
        cb.setTypeface(null, on ? Typeface.BOLD : Typeface.NORMAL);
        cb.setTextColor(on ? OK_GREEN : 0xFF222222);
        if (row != null) row.setBackgroundColor(on ? TINT : 0);
    }

    static Button button(Context c, String text, View.OnClickListener l) {
        Button b = new Button(c); b.setText(text); b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); b.setAllCaps(false); b.setOnClickListener(l); return b;
    }

    /** A preset as a card: name + one line saying which values it changes; the last one pressed is highlighted. Pressing only runs the listener (it sets option values; it never starts anything). */
    static LinearLayout presetCard(Context c, final LinearLayout group, String name, String desc, final View.OnClickListener l) {
        final LinearLayout card = new LinearLayout(c); card.setOrientation(LinearLayout.VERTICAL);
        int p = (int) (8 * c.getResources().getDisplayMetrics().density);
        card.setPadding(p, p, p, p); card.setClickable(true);
        final TextView t = new TextView(c); t.setText(name); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); t.setTypeface(null, Typeface.BOLD); t.setTextColor(0xFF222222);
        final TextView d = new TextView(c); d.setText(desc); d.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); d.setTextColor(0xFF555555);
        card.addView(t); card.addView(d);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT); lp.bottomMargin = p / 2; card.setLayoutParams(lp);
        card.setBackgroundColor(0x11000000);
        card.setMinimumHeight((int) (48 * c.getResources().getDisplayMetrics().density));
        card.setOnClickListener(v -> {
            for (int i = 0; i < group.getChildCount(); i++) { View ch = group.getChildAt(i); ch.setBackgroundColor(0x11000000); }
            card.setBackgroundColor(TINT | 0x44000000);
            t.setText("● " + name);
            l.onClick(v);
        });
        return card;
    }

    static String stateText(CheckBox cb) { return cb.getText().toString(); }
}
