package dev.raony.brunner;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.zip.CRC32;

// The Android HID API carries the report ID separately. The controller's
// checksum covers the HIDP output header, ID and all 73 bytes before the CRC.
final class DualSenseReport {
    static final int ID = 0x31;

    static boolean isNeutral(byte[] effect) {
        return effect[10] == 5 && effect[21] == 5;
    }

    static byte[] neutral() {
        byte[] effect = new byte[47];
        effect[0] = 12;
        effect[10] = effect[21] = 5;
        return effect;
    }

    // BluetoothHidHost.sendData takes the entire report as hexadecimal.
    static String encodeHost(byte[] effect, int sequence) {
        byte[] payload = encode(effect, sequence).array();
        char[] text = new char[2 + 2 * payload.length];
        for (int i = 0; i <= payload.length; ++i) {
            int value = i == 0 ? ID : payload[i - 1] & 255;
            text[2 * i] = Character.forDigit(value >> 4, 16);
            text[2 * i + 1] = Character.forDigit(value & 15, 16);
        }
        return new String(text);
    }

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
