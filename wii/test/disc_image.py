"""[new file] [PS2] Small PS2 disc images for packed.py and folder.py, plain and packed."""
import random, struct

S = 2048


def iso(serial, seed, tail=0):
    """A small ISO9660 disc: SYSTEM.CNF and the program, part of it easy to pack and part not."""
    r = random.Random(seed)
    cnf = f"BOOT2 = cdrom0:\\{serial};1\r\nVER = 1.00\r\nVMODE = NTSC\r\n".encode()
    elf = b"\x7fELF" + bytes(r.getrandbits(8) for _ in range(90000)) + b"PlayStation 2 " * 9000 + bytes(50000) + \
        bytes(r.choice(b"abcdefgh \n") for _ in range(70001))
    both = lambda v: struct.pack("<I", v) + struct.pack(">I", v)        # noqa: E731

    def record(name, lba, size, flags=0):
        n = 33 + len(name) + (len(name) + 1) % 2
        return (bytes([n, 0]) + both(lba) + both(size) + bytes(7) + bytes([flags, 0, 0]) + b"\1\0\0\1" + bytes([len(name)]) + name).ljust(n, b"\0")

    root = record(b"\0", 20, S, 2) + record(b"\1", 20, S, 2) + record(serial.encode() + b";1", 24, len(elf)) + record(b"SYSTEM.CNF;1", 22, len(cnf))
    end = 24 + (len(elf) + S - 1) // S + 3
    pvd = bytearray(S); pvd[0] = 1; pvd[1:7] = b"CD001\1"; pvd[80:88] = both(end); pvd[128:132] = struct.pack("<H", S) + struct.pack(">H", S)
    pvd[156:190] = record(b"\0", 20, S, 2)
    disc = bytearray(end * S)
    disc[16 * S:17 * S] = pvd; disc[20 * S:20 * S + len(root)] = root; disc[22 * S:22 * S + len(cnf)] = cnf; disc[24 * S:24 * S + len(elf)] = elf
    return bytes(disc) + bytes(tail)


def pack(disc, magic, squeeze, align=0, block=S, keep=False):
    """keep: also blocks that got no smaller stay packed."""
    n = (len(disc) + block - 1) // block
    at, index, out = 24 + 4 * (n + 1), [], b""
    for i in range(n):
        while (at + len(out)) % (1 << align): out += b"X"               # noqa: E701
        b = disc[i * block:(i + 1) * block]; z = squeeze(b)
        plain = len(z) >= len(b) and not keep
        index.append((at + len(out)) >> align | (0x80000000 if plain else 0)); out += b if plain else z
    while (at + len(out)) % (1 << align): out += b"X"                   # noqa: E701
    index.append((at + len(out)) >> align)
    return magic + struct.pack("<IQIBBH", 0, len(disc), block, 1, align, 0) + struct.pack(f"<{n + 1}I", *index) + out
