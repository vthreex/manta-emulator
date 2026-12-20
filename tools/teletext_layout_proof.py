"""Check the VBI packet layout against the hash-validated original firmware.

This is static evidence, not proof of teletext display or channel naming.
"""
import argparse
import json
import struct
from pathlib import Path
from mips_join_proof import BASE, load_image


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--firmware', required=True)
    p.add_argument('--report', required=True)
    a = p.parse_args()
    image = load_image(a.firmware)
    # Exact instructions: consumer marker, copy start/length, MRAG and page digits.
    expected = {
        0x80455078: 0x24840004,  # addiu a0,a0,4
        0x8045507c: 0x90430001,  # lbu v1,1(v0)
        0x80455084: 0x24020027,
        0x804550dc: 0x2406002c,
        0x805c10e0: 0x90830003,
        0x805c10ec: 0x90840002,
        0x805c3338: 0x92230004,
        0x805c3348: 0x92220005,
        # Original GE MIU selector/address helpers and explicit TEXT format 9.
        0x80525dd4: 0x7c8206c0,
        0x80525dd8: 0x3c0207ff,
        0x80525ddc: 0x3442ffff,
        0x80525de4: 0x00821024,
        0x80525df4: 0x10a00003,
        0x80525dfc: 0x3c028000,
        0x80525e00: 0x00c23025,
        0x80455e88: 0x24020009,
        # Original GE gradient driver pairs the coordinate axis and command.
        0x805233a4: 0x24050072,
        0x80523408: 0x24131000,
        0x8052327c: 0x24050074,
        0x805232e0: 0x36732000,
        # Slicer descriptor setup 80527F48: address/8 bytes, bit 27 -> MIU1, enable 0x82.
        0x80527f74: 0xa0e46e74,  # sb a0,0x6e74(a3)
        0x80527f64: 0x7c630600,  # ext v1,v1,24,1 (MIU1 select)
        0x80527f98: 0x2403ff82,  # li v1,0x82 -> 0x6E3D
        # Ring reader: data-present bit, 1-based slot (base-0x30+R*48), empty test W-1, reset R=W.
        0x80527f1c: 0x7c4201c0,  # ext v0,v0,7,1 (0x6E41 bit 7)
        0x805277fc: 0x946487e8,  # lhu a0,slots
        0x8052782c: 0x2484ffd0,  # addiu a0,a0,-0x30
        0x80527740: 0x2462ffff,  # addiu v0,v1,-1 (consume through W-1)
        0x80527758: 0x00441026,  # xor v0,v0,a0 (empty when R == W-1)
        0x80527c98: 0xaca287d8,  # sw v0,R (reset R = W)
        # Packet 8/30: initial page from ring+5, M1 = byte 8 bit 3, M2/M3 = byte 10 bits 2..3,
        # format 1 for designation < 2, NI+time copied raw from ring+11, status display at ring+24.
        0x805c3580: 0x26240005,  # addiu a0,s1,5
        0x805c367c: 0x0c1706e0,  # jal 805C1B80
        0x805c1bfc: 0x7d0200c0,  # ext v0,t0,3,1
        0x805c1bf0: 0x3066000c,  # andi a2,v1,0xc
        0x805c1c08: 0x00063042,  # srl a2,a2,1
        0x805c1c40: 0x24033f7f,  # li v1,0x3f7f (no subcode)
        0x805c36a4: 0x2d220002,  # sltiu v0,t1,2
        0x805c4150: 0x9064000b,  # lbu a0,11(v1)
        0x805c4160: 0xa04404a0,  # sb a0,0x4a0(v0)
        0x805c371c: 0x90620018,  # lbu v0,24(v1)
    }
    for pc, word in expected.items():
        actual = struct.unpack_from('<I', image, pc - BASE)[0]
        assert actual == word, (hex(pc), hex(actual), hex(word))
    ham = bytes.fromhex('15 02 49 5e 64 73 38 2f d0 c7 8c 9b a1 b6 fd ea')
    table = image[0x806466c0 - BASE:0x806467c0 - BASE]
    assert [table[b] for b in ham] == list(range(16))
    result = dict(result='PASS', scope='static original-firmware layout only',
                  exact_instructions=len(expected), hamming_codes=16,
                  slot_copy_offset=4, copied_bytes=44, marker_slot_offset=5,
                  mrag_slot_offsets=[6, 7], page_digits_slot_offsets=[8, 9],
                  reader='slot = base + (R-1)*48; consumes R up to W-1; reset sets R = W',
                  packet_830_initial_page_ring_offset=5, packet_830_ni_ring_offset=11,
                  packet_830_status_display_ring_offset=24,
                  displayed_page_verified=False, channel_name_verified=False)
    Path(a.report).write_text(json.dumps(result, indent=2) + '\n')
    print('PASS: original VBI consumer layout and Hamming codes; runtime display unverified')


if __name__ == '__main__':
    main()
