package dev.muns.hengeprobe;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

/**
 * One clone pick list for every place that asks for a clone (base for a COW clone, clone boot, Recovery boot).
 * A row shows only name, last-run state and really allocated size (G7CloneHistory.compactLine); made date, restore state, warnings and the long history text
 * (earlier boots, partitions) are folded behind "자세히". The chosen row has a radio mark and a thick border, and the chosen name is written under the list.
 * Nothing here starts anything: the dialog's own button does. The brief-line text is G7CloneHistory.briefLine (no Android classes, host-tested).
 */
final class G7ClonePicker {
    static final int GREEN = 0xFF1B6E2D, GREY = 0xFF9AA0A6;

    /** What a row says; built from files by of(), or directly by tests through shortLine(). */
    static final class Row {
        final File dir; final String name, compact, brief, detail;
        Row(File dir, String name, String compact, String brief, String detail) { this.dir = dir; this.name = name; this.compact = compact; this.brief = brief; this.detail = detail; }
    }

    static Row of(File filesDir, File priv, File dir) {
        String name = dir.getName();
        boolean cow = G7Storage.isCowDir(dir);
        long allocated, madeMs;
        if (cow) {
            allocated = G7CloneHistory.allocatedDir(dir);
            madeMs = new File(dir, G7Storage.COW_MARKER).lastModified();
        } else {
            File mk = new File(dir, G7Clone.MARKER);
            allocated = G7CloneHistory.allocatedOf(mk); madeMs = mk.lastModified();
        }
        String made = madeMs > 0 ? G7CloneHistory.fmtDate(madeMs) + " 생성" : null;
        String brief = G7CloneHistory.briefLine(cow, cow ? G7Storage.cowBase(dir) : null, cow ? null : G7Clone.markerSourceState(dir), made, allocated);
        String warn = "";
        try { warn = G7StartRefusal.bootNote(cow, cow ? null : G7Storage.cowDependents(new File(priv, "clones"), name)); } catch (RuntimeException e) { warn = ""; }
        if (!warn.isEmpty()) brief = brief + "\n" + warn;
        String compact = G7CloneHistory.compactLine(G7CloneHistory.bootsOf(filesDir, name), allocated, !warn.isEmpty());
        return new Row(dir, name, compact, brief, G7CloneHistory.label(filesDir, priv, dir));
    }

    static List<Row> rowsOf(File filesDir, File priv, List<File> dirs) {
        List<Row> r = new ArrayList<>(); for (File d : dirs) r.add(of(filesDir, priv, d)); return r;
    }

    interface OnPick { void picked(int index); }

    /** The list view. `selected` -1 = nothing chosen yet. The returned holder's selection() is read by the dialog's positive button. */
    static final class View2 {
        final LinearLayout root; int sel;
        View2(LinearLayout root, int sel) { this.root = root; this.sel = sel; }
        int selection() { return sel; }
    }

    static View2 build(Context c, List<Row> rows, int selected, final String selectedPrefix, final OnPick cb) {
        final float d = c.getResources().getDisplayMetrics().density;
        final LinearLayout root = new LinearLayout(c); root.setOrientation(LinearLayout.VERTICAL); root.setPadding((int) (12 * d), (int) (4 * d), (int) (12 * d), (int) (4 * d));
        final TextView label = new TextView(c); label.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); label.setTypeface(null, android.graphics.Typeface.BOLD);
        final int n = rows.size();
        final LinearLayout[] cards = new LinearLayout[n]; final RadioButton[] radios = new RadioButton[n];
        final View2 res = new View2(root, selected);
        final Runnable paint = () -> {
            for (int i = 0; i < n; i++) {
                boolean on = i == res.sel; radios[i].setChecked(on);
                GradientDrawable g = new GradientDrawable(); g.setCornerRadius(8 * d); g.setStroke((int) ((on ? 3 : 1) * d), on ? GREEN : GREY); g.setColor(on ? 0x141B6E2D : 0x00000000);
                cards[i].setBackground(g);
            }
            label.setText(selectedPrefix + ": " + (res.sel < 0 ? "아직 고르지 않음" : rows.get(res.sel).name));
        };
        for (int i = 0; i < n; i++) {
            final int idx = i; final Row row = rows.get(i);
            LinearLayout card = new LinearLayout(c); card.setOrientation(LinearLayout.VERTICAL); card.setPadding((int) (10 * d), (int) (8 * d), (int) (10 * d), (int) (8 * d));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2); lp.setMargins(0, (int) (4 * d), 0, (int) (4 * d)); card.setLayoutParams(lp);
            RadioButton rb = new RadioButton(c); rb.setText(row.name + "\n" + row.compact); rb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); rb.setClickable(false); card.addView(rb);
            final TextView det = new TextView(c); det.setText(row.brief + "\n\n" + row.detail); det.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); det.setVisibility(View.GONE); det.setPadding((int) (32 * d), 0, 0, 0);
            final TextView more = new TextView(c); more.setText("자세히 ▾"); more.setTextColor(GREEN); more.setPadding((int) (32 * d), (int) (4 * d), 0, (int) (4 * d));
            more.setOnClickListener(v -> { boolean open = det.getVisibility() == View.VISIBLE; det.setVisibility(open ? View.GONE : View.VISIBLE); more.setText(open ? "자세히 ▾" : "접기 ▴"); });
            card.addView(more); card.addView(det);
            card.setOnClickListener(v -> { res.sel = idx; paint.run(); if (cb != null) cb.picked(idx); });
            cards[i] = card; radios[i] = rb; root.addView(card);
        }
        root.addView(label);
        paint.run();
        return res;
    }
}
