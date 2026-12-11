"""Pure-Python FAT32 virtual pendrive builder for the Manta emulator's usb-insert= hot-plug."""
import os
import struct
import tempfile
from pathlib import Path


def bdma_crc32(data: bytes) -> int:
    """MStar BDMA hardware CRC-32 (poly 0x04C11DB7, MSB-first, init 0)."""
    crc = 0
    for b in data:
        crc ^= b << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if (crc & 0x80000000) else (crc << 1) & 0xFFFFFFFF
    return crc


def prepare_merge_bin(raw: bytes) -> bytes:
    """If raw is a plain 8 MB flash dump, cut to 0x7E0000 and append the big-endian BDMA CRC-32 the TV updater checks."""
    target = 0x7E0000
    if len(raw) >= target:
        buf = bytearray(raw[:target])
    else:
        buf = bytearray(raw) + bytearray(target - len(raw))
    crc = bdma_crc32(buf[:-4])
    struct.pack_into('>I', buf, target - 4, crc)
    return bytes(buf)


def _make_83_name(filename: str, used: set) -> bytes:
    stem, _, ext = filename.upper().rpartition('.')
    if not stem:
        stem, ext = ext, ''
    clean = lambda s: ''.join(c if ('A' <= c <= 'Z' or '0' <= c <= '9' or c in '_-$~') else '_' for c in s)
    stem = clean(stem)[:8] or 'FILE'
    ext = clean(ext)[:3]
    cand = (stem.ljust(8) + ext.ljust(3)).encode('ascii')
    idx = 1
    while cand in used:
        sfx = f'~{idx}'
        cand = ((stem[: 8 - len(sfx)] + sfx).ljust(8) + ext.ljust(3)).encode('ascii')
        idx += 1
    used.add(cand)
    return cand


def build_fat32_image(file_paths, merge_bin_fix: bool = True, out_path: str = '') -> str:
    """Build a minimal valid FAT32 volume image containing the given files (flat in root dir)."""
    entries = []
    used_names = set()
    for fp in file_paths:
        p = Path(fp)
        if not p.is_file():
            continue
        data = p.read_bytes()
        if merge_bin_fix and p.name.upper() == 'MERGE.BIN' and len(data) >= 0x7E0000:
            data = prepare_merge_bin(data)
        entries.append((_make_83_name(p.name, used_names), data))

    bps = 512
    spc = 8  # 4 KiB clusters
    cluster_bytes = bps * spc
    reserved = 32
    num_fats = 2

    data_clusters = 1  # cluster 2 = root directory
    for _, data in entries:
        data_clusters += max(1, (len(data) + cluster_bytes - 1) // cluster_bytes)

    # FAT32 needs >= 65525 clusters to be strictly valid FAT32; keep total image compact (~33 MB min) or
    # use FAT16 when small? MStar Chakra3 mounts FAT32 with >= 65525 clusters OR FAT16 (<32MB).
    # Actually, FAT16 is tiny (e.g. 2-16 MB) and universally mounted by MStar Chakra3 USB mass storage!
    total_data_bytes = sum(len(d) for _, d in entries)
    if total_data_bytes <= 24 * 1024 * 1024:
        return _build_fat16_image(entries, out_path)

    total_clusters = max(65536, data_clusters + 64)
    fat_sectors = ((total_clusters + 2) * 4 + bps - 1) // bps
    total_sectors = reserved + num_fats * fat_sectors + total_clusters * spc

    img = bytearray(total_sectors * bps)
    # Boot sector (BPB)
    img[0:3] = b'\xEB\x58\x90'
    img[3:11] = b'MANTAUSB'
    struct.pack_into('<HBHBHHBHHHII', img, 11, bps, spc, reserved, num_fats, 0, 0, 0xF8, 0, 63, 255, 0, total_sectors)
    struct.pack_into('<IHHIHH', img, 36, fat_sectors, 0, 0, 2, 1, 6)
    img[64] = 0x80
    img[66] = 0x29
    struct.pack_into('<I', img, 67, 0x20261201)
    img[71:82] = b'MANTA_USB  '
    img[82:90] = b'FAT32   '
    img[510:512] = b'\x55\xAA'

    # FSInfo sector 1
    struct.pack_into('<I', img, bps, 0x41615252)
    struct.pack_into('<III', img, bps + 484, 0x61417272, total_clusters - data_clusters, data_clusters + 2)
    struct.pack_into('<I', img, bps + 508, 0xAA550000)

    fat_off = reserved * bps
    data_off = (reserved + num_fats * fat_sectors) * bps

    def set_fat(cl, val):
        struct.pack_into('<I', img, fat_off + cl * 4, val & 0x0FFFFFFF)

    set_fat(0, 0x0FFFFFF8)
    set_fat(1, 0x0FFFFFFF)
    set_fat(2, 0x0FFFFFFF)  # root dir

    next_cl = 3
    root_off = data_off
    dir_idx = 0
    for name83, data in entries:
        first_cl = next_cl if data else 0
        n_cl = (len(data) + cluster_bytes - 1) // cluster_bytes if data else 0
        for i in range(n_cl):
            cl = next_cl + i
            set_fat(cl, cl + 1 if i + 1 < n_cl else 0x0FFFFFFF)
            chunk = data[i * cluster_bytes : (i + 1) * cluster_bytes]
            off = data_off + (cl - 2) * cluster_bytes
            img[off : off + len(chunk)] = chunk
        next_cl += n_cl

        e_off = root_off + dir_idx * 32
        img[e_off : e_off + 11] = name83
        img[e_off + 11] = 0x20  # ARCHIVE
        struct.pack_into('<H', img, e_off + 20, (first_cl >> 16) & 0xFFFF)
        struct.pack_into('<H', img, e_off + 26, first_cl & 0xFFFF)
        struct.pack_into('<I', img, e_off + 28, len(data))
        dir_idx += 1

    # Mirror FAT1 -> FAT2
    fat_bytes = fat_sectors * bps
    img[fat_off + fat_bytes : fat_off + 2 * fat_bytes] = img[fat_off : fat_off + fat_bytes]

    dest = out_path or os.path.join(tempfile.gettempdir(), f'manta_usb_{os.getpid()}.img')
    Path(dest).write_bytes(img)
    return dest


def _build_fat16_image(entries, out_path: str = '') -> str:
    """Compact FAT16 image (4..28 MB) — fast to build and natively supported by MStar Chakra3."""
    bps = 512
    spc = 8  # 4 KiB clusters
    cluster_bytes = bps * spc
    reserved = 4
    num_fats = 2
    root_entries = 512
    root_sectors = (root_entries * 32) // bps

    needed_clusters = 16
    for _, data in entries:
        needed_clusters += max(1, (len(data) + cluster_bytes - 1) // cluster_bytes)
    # FAT16 requires >= 4085 clusters (4096 * 4KB = 16 MB minimum, or use spc=1 -> 2.1 MB!)
    if needed_clusters < 4096:
        spc = 1
        cluster_bytes = bps
        needed_clusters = 16
        for _, data in entries:
            needed_clusters += max(1, (len(data) + cluster_bytes - 1) // cluster_bytes)
    total_clusters = max(4120, needed_clusters + 64)
    if total_clusters > 65500:
        spc = 8
        cluster_bytes = bps * spc
        total_clusters = max(4120, (sum(len(d) for _, d in entries) // cluster_bytes) + 128)

    fat_sectors = ((total_clusters + 2) * 2 + bps - 1) // bps
    total_sectors = reserved + num_fats * fat_sectors + root_sectors + total_clusters * spc

    img = bytearray(total_sectors * bps)
    img[0:3] = b'\xEB\x3C\x90'
    img[3:11] = b'MANTAUSB'
    tot16 = total_sectors if total_sectors < 65536 else 0
    tot32 = 0 if total_sectors < 65536 else total_sectors
    struct.pack_into('<HBHBHHBHHHII', img, 11, bps, spc, reserved, num_fats, root_entries, tot16, 0xF8, fat_sectors, 63, 255, 0, tot32)
    img[36] = 0x80
    img[38] = 0x29
    struct.pack_into('<I', img, 39, 0x20261201)
    img[43:54] = b'MANTA_USB  '
    img[54:62] = b'FAT16   '
    img[510:512] = b'\x55\xAA'

    fat_off = reserved * bps
    root_off = (reserved + num_fats * fat_sectors) * bps
    data_off = root_off + root_sectors * bps

    def set_fat(cl, val):
        struct.pack_into('<H', img, fat_off + cl * 2, val & 0xFFFF)

    set_fat(0, 0xFFF8)
    set_fat(1, 0xFFFF)

    next_cl = 2
    for idx, (name83, data) in enumerate(entries):
        if idx >= root_entries:
            break
        first_cl = next_cl if data else 0
        n_cl = (len(data) + cluster_bytes - 1) // cluster_bytes if data else 0
        for i in range(n_cl):
            cl = next_cl + i
            set_fat(cl, cl + 1 if i + 1 < n_cl else 0xFFFF)
            chunk = data[i * cluster_bytes : (i + 1) * cluster_bytes]
            off = data_off + (cl - 2) * cluster_bytes
            img[off : off + len(chunk)] = chunk
        next_cl += n_cl

        e_off = root_off + idx * 32
        img[e_off : e_off + 11] = name83
        img[e_off + 11] = 0x20
        struct.pack_into('<H', img, e_off + 26, first_cl & 0xFFFF)
        struct.pack_into('<I', img, e_off + 28, len(data))

    fat_bytes = fat_sectors * bps
    img[fat_off + fat_bytes : fat_off + 2 * fat_bytes] = img[fat_off : fat_off + fat_bytes]

    dest = out_path or os.path.join(tempfile.gettempdir(), f'manta_usb_{os.getpid()}.img')
    Path(dest).write_bytes(img)
    return dest
