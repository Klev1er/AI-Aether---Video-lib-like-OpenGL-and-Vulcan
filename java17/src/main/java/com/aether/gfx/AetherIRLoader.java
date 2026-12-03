package com.aether.gfx;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;

/**
 * Loads AetherIR (.air) binary bytecode compiled by AetherC from AetherSL (.asl) sources.
 */
public final class AetherIRLoader {
    public record CompiledModule(
        int version,
        int flags,
        int ruleCount,
        int passCount,
        int kernelCount,
        long sourceHash64,
        String irJsonPayload
    ) {}

    public static CompiledModule load(Path airFile) throws IOException {
        byte[] raw = Files.readAllBytes(airFile);
        if (raw.length < 32) throw new IOException("Truncated .air file");
        ByteBuffer buf = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN);
        if (buf.get() != 'A' || buf.get() != 'I' || buf.get() != 'R' || buf.get() != 0x17) {
            throw new IOException("Invalid AetherIR magic");
        }
        int version      = Short.toUnsignedInt(buf.getShort());
        int flags        = Short.toUnsignedInt(buf.getShort());
        int ruleCount    = buf.getInt();
        int passCount    = buf.getInt();
        int kernelCount  = buf.getInt();
        int payloadSize  = buf.getInt();
        long sourceHash  = buf.getLong();

        byte[] payload = new byte[payloadSize];
        buf.get(payload);
        return new CompiledModule(
            version, flags, ruleCount, passCount, kernelCount, sourceHash,
            new String(payload, StandardCharsets.UTF_8)
        );
    }
}
