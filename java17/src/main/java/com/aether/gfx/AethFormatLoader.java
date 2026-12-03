package com.aether.gfx;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;

/**
 * Zero-copy loader for the Aether Binary Meshlet Format (.aeth, v0x1701).
 * Maps or reads directly into off-heap DirectByteBuffer ready for JNI or Vulkan SSBO upload.
 */
public final class AethFormatLoader {
    public static final int HEADER_SIZE = 64;
    public static final int MESHLET_DESC_SIZE = 64;

    public record Header(
        int version,
        int flags,
        int meshletCount,
        int totalVertices,
        int totalTriangles,
        int materialCount,
        long meshletOffset,
        long vertexSoaOffset,
        long indexOffset,
        long materialOffset
    ) {}

    public record SceneBuffer(Header header, ByteBuffer directData, int byteSize) {}

    public static SceneBuffer loadDirect(Path aethFile) throws IOException {
        try (FileChannel ch = FileChannel.open(aethFile, StandardOpenOption.READ)) {
            long fileSize = ch.size();
            if (fileSize < HEADER_SIZE || fileSize > Integer.MAX_VALUE) {
                throw new IOException("Invalid .aeth file size: " + fileSize);
            }
            ByteBuffer direct = ByteBuffer.allocateDirect((int) fileSize).order(ByteOrder.LITTLE_ENDIAN);
            while (direct.hasRemaining()) {
                if (ch.read(direct) < 0) break;
            }
            direct.flip();
            Header hdr = parseHeader(direct);
            return new SceneBuffer(hdr, direct, (int) fileSize);
        }
    }

    public static Header parseHeader(ByteBuffer buf) throws IOException {
        ByteBuffer le = buf.duplicate().order(ByteOrder.LITTLE_ENDIAN);
        le.position(0);
        if (le.get() != 'A' || le.get() != 'E' || le.get() != 'T' || le.get() != 'H') {
            throw new IOException("Bad .aeth magic bytes");
        }
        int version         = Short.toUnsignedInt(le.getShort());
        int flags           = Short.toUnsignedInt(le.getShort());
        int meshletCount    = le.getInt();
        int totalVertices   = le.getInt();
        int totalTriangles  = le.getInt();
        int materialCount   = le.getInt();
        long meshletOffset  = le.getLong();
        long vertexOffset   = le.getLong();
        long indexOffset    = le.getLong();
        long materialOffset = le.getLong();
        return new Header(version, flags, meshletCount, totalVertices, totalTriangles,
                          materialCount, meshletOffset, vertexOffset, indexOffset, materialOffset);
    }
}
