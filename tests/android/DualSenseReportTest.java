package dev.raony.brunner;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;

public final class DualSenseReportTest {
    public static void main(String[] args) {
        byte[] neutral = new byte[47];
        neutral[0] = 12;
        neutral[10] = neutral[21] = 5;
        // Reference CRCs include the 0xA2 HIDP header and 0x31 report ID.
        int[] reference = { 0x328495e6, 0x4eb8614f, 0xca46f532, 0x328495e6 };
        int index = 0;
        for (int sequence : new int[] { 0, 1, 15, 16 }) {
            ByteBuffer data = DualSenseReport.encode(neutral, sequence).order(ByteOrder.LITTLE_ENDIAN);
            if (DualSenseReport.ID != 0x31 || data.remaining() != 77 || data.get() != (byte)(sequence << 4)
                    || data.get() != 0x10 || data.getInt(73) != reference[index++]) {
                throw new AssertionError("Wrong Bluetooth framing for sequence " + sequence);
            }
        }
        byte[] effect = new byte[47];
        for (int i = 0; i < effect.length; i++) {
            effect[i] = (byte)(i + 1);
        }
        ByteBuffer packet = DualSenseReport.encode(effect, 2);
        byte[] decoded = new byte[47];
        packet.position(2).get(decoded);
        if (!Arrays.equals(effect, decoded)) {
            throw new AssertionError("Altered effects payload");
        }
    }
}
