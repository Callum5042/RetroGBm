package com.retrogbm.backup;

import static org.junit.Assert.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** Exercises the actual file format and staging/commit code used by the Android SAF pickers. */
public class SaveArchiveTest {
    @Rule public final TemporaryFolder tmp = new TemporaryFolder();
    private final String save = "RomData/Street Racer.gb.save";
    private final String state = "SaveStates/Street Racer.gb/Quick Save 1.state";
    private static final String format = "RetroGBm-saves.txt";
    private static final byte[] v1 = bytes("RetroGBm save backup v1\n");
    private static byte[] bytes(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    private Path root() throws Exception { return tmp.newFolder().toPath(); }
    private static void put(Path root, String name, byte[] data) throws Exception {
        Path file = root.resolve(name); Files.createDirectories(file.getParent()); Files.write(file, data);
    }
    private static byte[] archive(Path docs) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream(); SaveArchive.exportTo(docs, out); return out.toByteArray();
    }
    private static SaveArchive.Result restore(Path docs, byte[] data) throws Exception {
        return SaveArchive.importFrom(docs, new ByteArrayInputStream(data));
    }
    private static byte[] customZip(Map<String, byte[]> data, boolean marker) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            if (marker) { zip.putNextEntry(new ZipEntry(format)); zip.write(v1); zip.closeEntry(); }
            for (Map.Entry<String,byte[]> e : data.entrySet()) {
                zip.putNextEntry(new ZipEntry(e.getKey())); zip.write(e.getValue()); zip.closeEntry();
            }
        }
        return out.toByteArray();
    }
    private static long fileCount(Path root) throws Exception {
        try (java.util.stream.Stream<Path> files = Files.walk(root)) { return files.filter(Files::isRegularFile).count(); }
    }

    @Test public void originalNamesRoundTripWithoutRomProfileOrDeviceData() throws Exception {
        Path src = root(), dest = root(); Map<String, byte[]> allowed = new HashMap<>();
        allowed.put(save, new byte[8193]); allowed.put(state, bytes("slot data"));
        allowed.put("RomData/My game.GBC.save", bytes("legacy battery")); allowed.put("RomData/GBA.gba.sav", bytes("raw gba"));
        allowed.put("SaveStates/My game.GBC/Evening Ω.state", bytes("legacy state"));
        for (Map.Entry<String, byte[]> e : allowed.entrySet()) put(src, e.getKey(), e.getValue());
        for (String other : new String[]{"profile.json", "ROMS/Homebrew.gb", "RomData/GBA.gba",
                "SaveStates/Debug.log", "RomData/hidden.xml", "docs/readme"}) {
            put(src, other, bytes("not in archive"));
        }
        byte[] zip = archive(src);
        SaveArchive.Result r = restore(dest, zip);
        assertEquals(allowed.size(), r.added); assertEquals(0, r.unchanged); assertEquals(allowed.size(), fileCount(dest));
        for (Map.Entry<String, byte[]> e : allowed.entrySet()) assertArrayEquals(e.getValue(), Files.readAllBytes(dest.resolve(e.getKey())));
        r = restore(dest, zip); assertEquals(0, r.added); assertEquals(allowed.size(), r.unchanged);
    }
    @Test public void conflictsLeaveExistingAndMissingFilesUntouched() throws Exception {
        Path src = root(), dest = root();
        put(src, save, bytes("backup")); put(src, state, bytes("old")); put(dest, state, bytes("newer"));
        assertThrows(IOException.class, () -> restore(dest, archive(src)));
        assertFalse(Files.exists(dest.resolve(save))); assertArrayEquals(bytes("newer"), Files.readAllBytes(dest.resolve(state)));
        assertEquals(1, fileCount(dest));
    }
    @Test public void rejectsIncompleteZipBeforeCommitting() throws Exception {
        Path src = root(), dest = root(); put(src, save, bytes("backup")); byte[] good = archive(src);
        assertThrows(IOException.class, () -> restore(dest, Arrays.copyOf(good, good.length - 12)));
        assertEquals(0, fileCount(dest));
    }
    @Test public void refusesUnknownMissingFormatAndEmptyBackups() throws Exception {
        Path dest = root();
        Map<String,byte[]> data = new HashMap<>(); data.put(save, bytes("data"));
        assertThrows(IOException.class, () -> restore(dest, customZip(data, false)));
        data.put(format, bytes("RetroGBm save backup v2\n"));
        assertThrows(IOException.class, () -> restore(dest, customZip(data, false)));
        assertThrows(IOException.class, () -> restore(dest, customZip(Collections.emptyMap(), true)));
        assertThrows(IOException.class, () -> archive(dest));
        assertEquals(0, fileCount(dest));
    }
    @Test public void rejectsWrongNamespaceCaseAliasesAndAdditionalFiles() throws Exception {
        Path dest = root(); Map<String, byte[]> data = new LinkedHashMap<>(); data.put(state, bytes("state"));
        for (String extra : new String[]{"SaveData/nohash/battery.save","SaveStates/K.gb/../bad.state", "profile.json",
                "SaveStates/other/File.state","RomData/A.gb.sav","SaveStates/Street Racer.gb/Quick SAVE 1.state"}) {
            data.put(extra, bytes("other"));
            assertThrows(IOException.class, () -> restore(dest, customZip(data, true)));
            data.remove(extra);
        }
        assertEquals(0, fileCount(dest));
    }
    @Test public void rejectsOversizeEntryBeforeCommit() throws Exception {
        Path dest = root(); Map<String, byte[]> data = new LinkedHashMap<>();
        data.put(state, bytes("slot")); data.put(save, new byte[(int)SaveArchive.MAX_FILE+1]);
        assertThrows(IOException.class, () -> restore(dest, customZip(data, true)));
        assertEquals(0, fileCount(dest));
    }
    @Test public void rejectsInvalidCrcOfStoredSave() throws Exception {
        Path dest = root();
        byte[] good = bytes("A unique plaintext battery payload");
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            zip.putNextEntry(new ZipEntry(format)); zip.write(v1); zip.closeEntry();
            ZipEntry entry = new ZipEntry(save); CRC32 crc = new CRC32(); crc.update(good);
            entry.setMethod(ZipEntry.STORED); entry.setSize(good.length); entry.setCompressedSize(good.length); entry.setCrc(crc.getValue());
            zip.putNextEntry(entry); zip.write(good); zip.closeEntry();
        }
        byte[] damaged = out.toByteArray();
        int i = new String(damaged, StandardCharsets.ISO_8859_1).indexOf(new String(good, StandardCharsets.ISO_8859_1));
        assertTrue(i>=0); damaged[i] ^= 1;
        assertThrows(IOException.class, () -> restore(dest, damaged)); assertEquals(0, fileCount(dest));
    }
    @Test public void rejectsSymlinkedDestinations() throws Exception {
        Path dest = root(), outside = root(), src = root();
        Files.createSymbolicLink(dest.resolve("RomData"), outside); put(src, save, bytes("data"));
        assertThrows(IOException.class, () -> restore(dest, archive(src))); assertEquals(0, fileCount(outside));
    }
}
