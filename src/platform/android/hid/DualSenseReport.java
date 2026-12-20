package dev.raony.brunner;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.zip.CRC32;

// The Android HID API carries the report ID separately. The controller's
// checksum covers the HIDP output header, ID and all 73 bytes before the CRC.
final class DualSenseReport {
    static final int ID = 0x31;

    static ByteBuffer encode(byte[] effect, int sequence) {
        if (effect.length != 47) {
            throw new IllegalArgumentException("Invalid DualSense effect size");
        }
        ByteBuffer payload = ByteBuffer.allocate(77).order(ByteOrder.LITTLE_ENDIAN);
        payload.put((byte)(sequence << 4)).put((byte)0x10).put(effect);
        CRC32 crc = new CRC32();
        crc.update(0xA2);
        crc.update(ID);
        crc.update(payload.array(), 0, 73);
        payload.putInt(73, (int)crc.getValue());
        return payload.rewind();
    }
}
