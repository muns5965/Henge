package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/**
 * Puts a freshly downloaded and already SHA-256 verified IPSW in place of the old one. The only file this class can replace is the IPSW itself: the new file must
 * have the same name and the exact expected size, and the swap is one atomic rename, so the old file is either still there or already the new one - never half.
 * It never touches the install pair, AUX, ROM, ECID or a COW clone. No Android classes (runs on a plain JVM).
 */
public final class G7IpswReplace {
    private G7IpswReplace() {}

    /** @return null on success, otherwise the reason (nothing was changed). */
    public static String replace(File fresh, File target, long expectSize) {
        if (fresh == null || target == null) return "파일 경로가 없습니다.";
        if (!fresh.isFile()) return "새로 받은 파일이 없습니다.";
        if (!fresh.getName().equals(target.getName())) return "파일 이름이 달라 바꾸지 않았습니다.";
        if (fresh.length() != expectSize) return "새 파일 크기가 기대값과 다릅니다(" + fresh.length() + " / " + expectSize + "). 기존 파일은 그대로입니다.";
        if (target.exists() && !target.isFile()) return "기존 IPSW 자리에 파일이 아닌 항목이 있어 바꾸지 않았습니다.";
        if (fresh.getAbsoluteFile().equals(target.getAbsoluteFile())) return "새 파일과 기존 파일이 같은 경로입니다.";
        try {
            Files.move(fresh.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException | RuntimeException e) {
            return "교체하지 못했습니다(기존 파일은 그대로): " + e;
        }
        File dir = fresh.getParentFile();
        if (dir != null && dir.isDirectory()) { String[] left = dir.list(); if (left != null && left.length == 0) dir.delete(); }   // an emptied scratch folder only
        return null;
    }
}
