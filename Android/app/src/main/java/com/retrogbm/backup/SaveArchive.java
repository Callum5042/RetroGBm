package com.retrogbm.backup;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;

import static java.nio.file.LinkOption.NOFOLLOW_LINKS;

/** Portable save-archive format. Both source and destination are restricted to app-specific
 * Documents. No URI grants, ROMs, preferences, logs, or arbitrary app files are transferred. */
public final class SaveArchive {
    private SaveArchive() {}
    private static final String FORMAT = "RetroGBm-saves.txt";
    private static final byte[] V1 = "RetroGBm save backup v1\n".getBytes(StandardCharsets.UTF_8);
    static final int MAX_FILES = 4096;
    static final long MAX_FILE = 16L << 20, MAX_DATA = 256L << 20, MAX_ZIP = 272L << 20;
    private static final int BUF = 32 * 1024;

    public static final class Result {
        public final int added, unchanged;
        Result(int added, int unchanged) { this.added = added; this.unchanged = unchanged; }
    }

    private static boolean leaf(String name) {
        return !name.isEmpty() && !name.equals(".") && !name.equals("..") &&
            name.length() <= 255 && name.indexOf('\\') < 0 && name.indexOf(':') < 0 &&
            name.chars().noneMatch(Character::isISOControl);
    }
    private static boolean romName(String n) {
        String s = n.toLowerCase(Locale.ROOT);
        return leaf(n) && (s.endsWith(".gb") || s.endsWith(".gbc") || s.endsWith(".gba"));
    }
    private static boolean stateName(String n) { return leaf(n) && n.length() > 6 && n.endsWith(".state"); }

    static boolean allowed(String name) {
        if (name.length() > 800) return false;
        String[] p = name.split("/", -1);
        if (p.length < 2 || p.length > 3) return false;
        for (String part : p) if (!leaf(part)) return false;
        if (p[0].equals("RomData") && p.length == 2) {
            int ext = p[1].lastIndexOf('.');
            if (ext < 0 || !romName(p[1].substring(0, ext))) return false;
            String rom = p[1].substring(0, ext).toLowerCase(Locale.ROOT);
            return rom.endsWith(".gba") ? p[1].endsWith(".sav") : p[1].endsWith(".save");
        }
        return p[0].equals("SaveStates") && p.length == 3 && romName(p[1]) && stateName(p[2]);
    }

    private static Path checked(Path root, String name) throws IOException {
        Path path = root;
        for (String part : name.split("/")) {
            path = path.resolve(part);
            if (Files.isSymbolicLink(path)) throw new IOException("Cannot transfer symbolic links");
        }
        return path;
    }

    // Stops before writing more than the limit, including streams without advertised lengths.
    private static long copy(InputStream in, OutputStream out, long limit, CRC32 crc) throws IOException {
        byte[] buffer = new byte[BUF]; long total = 0; int n;
        while ((n = in.read(buffer)) != -1) {
            if (n == 0) throw new IOException("Transfer stalled");
            total += n;
            if (total > limit) throw new IOException("Backup exceeds the size limit");
            out.write(buffer, 0, n);
            if (crc != null) crc.update(buffer, 0, n);
        }
        return total;
    }

    public static synchronized int exportTo(Path docs, OutputStream destination) throws IOException {
        TreeMap<String, Path> entries = new TreeMap<>();
        // Do not follow links, or even descend into ROM library folders.
        for (String top : new String[]{"RomData", "SaveStates"}) {
            Path base = checked(docs, top);
            if (!Files.isDirectory(base, NOFOLLOW_LINKS)) continue;
            try (java.util.stream.Stream<Path> paths = Files.walk(base, top.equals("RomData") ? 1 : 2)) {
                for (Iterator<Path> it = paths.iterator(); it.hasNext();) {
                    Path file = it.next();
                    String name = docs.relativize(file).toString().replace(File.separatorChar, '/');
                    if (!allowed(name)) continue;
                    if (Files.isSymbolicLink(file)) throw new IOException("Cannot transfer linked save files");
                    if (!Files.isRegularFile(file, NOFOLLOW_LINKS)) continue;
                    entries.put(name, file);
                    if (entries.size() > MAX_FILES) throw new IOException("Too many saves in this backup");
                }
            } catch (UncheckedIOException ex) { throw ex.getCause(); }
        }
        if (entries.isEmpty()) throw new IOException("No battery saves or save states were found");
        long total = 0;
        try (ZipOutputStream zip = new ZipOutputStream(new BufferedOutputStream(destination))) {
            zip.putNextEntry(new ZipEntry(FORMAT)); zip.write(V1); zip.closeEntry();
            for (Map.Entry<String, Path> file : entries.entrySet()) {
                zip.putNextEntry(new ZipEntry(file.getKey()));
                try (InputStream in = Files.newInputStream(checked(docs, file.getKey()), NOFOLLOW_LINKS)) {
                    total += copy(in, zip, Math.min(MAX_FILE, MAX_DATA - total), null);
                }
                zip.closeEntry();
            }
        }
        return entries.size();
    }

    private static boolean identical(Path a, Path b) throws IOException {
        if (!Files.isRegularFile(b, NOFOLLOW_LINKS) || Files.size(a) != Files.size(b)) return false;
        int block = BUF; byte[] left = new byte[block], right = new byte[block];
        try (DataInputStream x = new DataInputStream(Files.newInputStream(a));
             DataInputStream y = new DataInputStream(Files.newInputStream(b, NOFOLLOW_LINKS))) {
            for (long rest = Files.size(a); rest != 0;) {
                int n = (int)Math.min(rest, block);
                x.readFully(left, 0, n); y.readFully(right, 0, n);
                for (int i = 0; i < n; ++i) if (left[i] != right[i]) return false;
                rest -= n;
            }
            return x.read() == -1 && y.read() == -1;
        }
    }

    // ZipFile allocates its central-directory index on open. Bound that metadata beforehand
    // as well as the decompressed data. Classic single-disk ZIP is sufficient for this format.
    private static void checkDirectorySize(Path file) throws IOException {
        try (RandomAccessFile f = new RandomAccessFile(file.toFile(), "r")) {
            long length = f.length();
            int n = (int)Math.min(length, 22L + 65535);
            byte[] tail = new byte[n];
            f.seek(length - n); f.readFully(tail);
            ByteBuffer b = ByteBuffer.wrap(tail).order(ByteOrder.LITTLE_ENDIAN);
            for (int i = n - 22; i >= 0; --i) {
                if (b.getInt(i) != 0x06054b50 || i + 22 + (b.getShort(i + 20) & 65535) != n) continue;
                int count = b.getShort(i + 10) & 65535;
                long bytes = Integer.toUnsignedLong(b.getInt(i + 12));
                long offset = Integer.toUnsignedLong(b.getInt(i + 16));
                if (b.getShort(i + 4) != 0 || b.getShort(i + 6) != 0 ||
                        b.getShort(i + 8) != b.getShort(i + 10) || count > MAX_FILES + 1 ||
                        bytes > 8L * 1024 * 1024 || offset + bytes != length - n + i)
                    throw new IOException("Unsupported or oversized backup directory");
                return;
            }
            throw new IOException("Incomplete save backup");
        }
    }

    /** Read and validate the whole central directory and every payload before touching any save.
     * Never replace a user's existing file. Completed moves are idempotent after process death.
     * Caller opens only trusted, user-selected save backups, not arbitrary game downloads. */
    public static synchronized Result importFrom(Path docs, InputStream source) throws IOException {
        Path stage = Files.createTempDirectory(docs, ".restore-");
        try {
            Path archive = stage.resolve("archive");
            try (OutputStream out = Files.newOutputStream(archive, StandardOpenOption.CREATE_NEW)) {
                copy(source, out, MAX_ZIP, null);
            }
            checkDirectorySize(archive);
            List<String> names = new ArrayList<>(); Set<String> unique = new HashSet<>();
            long total = 0; boolean version = false;
            try (ZipFile zip = new ZipFile(archive.toFile())) {
                if (zip.size() > MAX_FILES + 1) throw new IOException("Too many entries in backup");
                Enumeration<? extends ZipEntry> entries = zip.entries();
                while (entries.hasMoreElements()) {
                    ZipEntry entry = entries.nextElement(); String name = entry.getName();
                    if (!unique.add(name.toLowerCase(Locale.ROOT))) throw new IOException("Duplicate save entry");
                    if (FORMAT.equals(name)) {
                        ByteArrayOutputStream marker = new ByteArrayOutputStream();
                        try (InputStream in = zip.getInputStream(entry)) { copy(in, marker, V1.length, null); }
                        if (!Arrays.equals(V1, marker.toByteArray())) throw new IOException("Unknown save backup version");
                        version = true; continue;
                    }
                    if (!allowed(name) || entry.isDirectory() || entry.getSize() < 0 ||
                            entry.getSize() > Math.min(MAX_FILE, MAX_DATA - total))
                        throw new IOException("Unsupported save backup entry");
                    Path local = checked(stage, name);
                    Files.createDirectories(local.getParent());
                    CRC32 crc = new CRC32(); long size;
                    try (InputStream in = zip.getInputStream(entry);
                         OutputStream out = Files.newOutputStream(local, StandardOpenOption.CREATE_NEW)) {
                        size = copy(in, out, entry.getSize(), crc);
                    }
                    if (size != entry.getSize() || crc.getValue() != entry.getCrc())
                        throw new IOException("A save file is incomplete or damaged");
                    total += size; names.add(name);
                }
            }
            if (!version || names.isEmpty()) throw new IOException("Not a RetroGBm save backup");

            List<String> pending = new ArrayList<>();
            for (String name : names) {
                Path dest = checked(docs, name);
                if (Files.notExists(dest, NOFOLLOW_LINKS)) pending.add(name);
                else if (!identical(stage.resolve(name), dest)) {
                    throw new IOException("A different save already exists: " + name +
                            ". No files were imported.");
                }
            }

            List<Path> installed = new ArrayList<>();
            try {
                for (String name : pending) {
                    Path dest = checked(docs, name);
                    Files.createDirectories(dest.getParent());
                    // Same filesystem. No REPLACE_EXISTING: local progress always wins.
                    Files.move(stage.resolve(name), dest);
                    installed.add(dest);
                }
            } catch (IOException ex) {
                for (Path path : installed) {
                    try { Files.delete(path); } catch (IOException rollback) { ex.addSuppressed(rollback); }
                }
                throw ex;
            }
            return new Result(installed.size(), names.size() - installed.size());
        } finally {
            // Staging belongs to this import only. Never delete pre-existing saves or ROMs.
            try (java.util.stream.Stream<Path> paths = Files.walk(stage)) {
                paths.sorted(Comparator.reverseOrder()).forEach(p -> {
                    try { Files.deleteIfExists(p); } catch (IOException ignored) { /* stale cache only */ }
                });
            } catch (IOException | UncheckedIOException ignored) { /* see above */ }
        }
    }
}
