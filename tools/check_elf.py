#!/usr/bin/env python3
"""Static checks on the firmware image, for when there is no board to flash.

Reads the ELF file directly (no toolchain needed) and checks the things that
stop a Cortex-M4 from booting at all if they are wrong:

  * the vector table sits at the start of flash and has the right length
  * word 0 is the top of RAM (initial stack pointer)
  * word 1 is Reset_Handler, with the Thumb bit set
  * the interrupts the firmware uses point at their handlers, every other
    entry points at Default_Handler, and reserved entries are zero
  * every loaded section fits inside the flash or RAM of an STM32F446RE
  * there is stack room left above the variables
  * nothing unexpected was linked in (no heap, no printf, no float library)

Passing this does not prove the firmware works on the board. It proves the
image is laid out so that it can start.

usage: check_elf.py build/stm32f446/railguard.elf
"""
import struct
import sys

FLASH = (0x08000000, 512 * 1024)
RAM = (0x20000000, 128 * 1024)
CORE_VECTORS = 16
NUM_IRQS = 97                     # STM32F446: interrupt numbers 0..96
RESERVED = {7, 8, 9, 10, 13}
USED = {15: "SysTick_Handler", CORE_VECTORS + 38: "USART2_IRQHandler"}  # USART2 is interrupt 38
MIN_STACK = 2048
FORBIDDEN = ("malloc", "free", "_sbrk", "printf", "sprintf", "snprintf", "__aeabi_fadd", "__aeabi_dadd")


def parse(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        sys.exit("not a 32-bit little-endian ELF file")
    (_typ, machine, _ver, entry, phoff, shoff, _flags, _ehsize, phentsize, phnum,
     shentsize, shnum, shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    sections = []
    for i in range(shnum):
        name, typ, flags, addr, off, size, link, _info, _align, entsize = struct.unpack_from(
            "<10I", data, shoff + i * shentsize)
        sections.append(dict(name=name, type=typ, flags=flags, addr=addr, off=off, size=size,
                             link=link, entsize=entsize))
    strtab = sections[shstrndx]

    def cstr(table, offset):
        start = table["off"] + offset
        return data[start:data.index(b"\0", start)].decode()

    for s in sections:
        s["name"] = cstr(strtab, s["name"])
    segments = []
    for i in range(phnum):
        typ, off, vaddr, paddr, filesz, memsz, _fl, _al = struct.unpack_from("<8I", data, phoff + i * phentsize)
        if typ == 1:  # PT_LOAD
            segments.append(dict(off=off, vaddr=vaddr, paddr=paddr, filesz=filesz, memsz=memsz))
    symbols = {}
    for s in sections:
        if s["type"] == 2:  # SHT_SYMTAB
            names = sections[s["link"]]
            for j in range(s["size"] // s["entsize"]):
                nm, value, _size, _info, _other, _shndx = struct.unpack_from("<IIIBBH", data, s["off"] + j * s["entsize"])
                symbols[cstr(names, nm)] = value
    return dict(data=data, machine=machine, entry=entry, sections=sections, segments=segments, symbols=symbols)


def inside(addr, size, region):
    return region[0] <= addr and addr + size <= region[0] + region[1]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    elf = parse(sys.argv[1])
    sym = elf["symbols"]
    failures = []
    checks = 0

    def check(ok, text):
        nonlocal checks
        checks += 1
        if not ok:
            failures.append(text)

    check(elf["machine"] == 40, "not an ARM image")

    by_name = {s["name"]: s for s in elf["sections"]}
    vec = by_name.get(".isr_vector")
    text = by_name.get(".text")
    if vec is None or text is None:
        sys.exit("FAIL: .isr_vector or .text section is missing")
    n = CORE_VECTORS + NUM_IRQS
    check(vec["addr"] == FLASH[0], f".isr_vector is at {vec['addr']:#010x}, not the start of flash")
    check(vec["size"] == 4 * n, f".isr_vector holds {vec['size'] // 4} entries, expected {n}")
    table = struct.unpack_from(f"<{vec['size'] // 4}I", elf["data"], vec["off"])

    top_of_ram = RAM[0] + RAM[1]
    check(table[0] == top_of_ram, f"initial stack pointer is {table[0]:#010x}, expected {top_of_ram:#010x}")
    check(table[0] % 8 == 0, "initial stack pointer is not 8-byte aligned")

    def is_handler(word, name):
        return name in sym and word == (sym[name] | 1)  # bit 0 set = Thumb code

    check(is_handler(table[1], "Reset_Handler"), "vector 1 is not Reset_Handler")
    check(elf["entry"] | 1 == table[1], "ELF entry point is not Reset_Handler")
    text_lo, text_hi = text["addr"], text["addr"] + text["size"]
    for i in range(2, min(n, len(table))):
        word = table[i]
        if i in RESERVED:
            check(word == 0, f"reserved vector {i} is {word:#010x}, expected 0")
            continue
        check(word & 1 == 1, f"vector {i} has no Thumb bit ({word:#010x})")
        check(text_lo <= (word & ~1) < text_hi, f"vector {i} points outside .text ({word:#010x})")
        expected = USED.get(i, "Default_Handler")
        check(is_handler(word, expected), f"vector {i} is not {expected}")

    for s in elf["sections"]:
        if s["flags"] & 2 and s["size"]:  # SHF_ALLOC
            check(inside(s["addr"], s["size"], FLASH) or inside(s["addr"], s["size"], RAM),
                  f"section {s['name']} at {s['addr']:#010x} is outside flash and RAM")
    image = 0
    for seg in elf["segments"]:
        check(inside(seg["paddr"], seg["filesz"], FLASH), f"segment loads at {seg['paddr']:#010x}, outside flash")
        image += seg["filesz"]
    data_sec = by_name.get(".data")
    if data_sec is not None and "_sidata" in sym:
        loads = [seg["paddr"] for seg in elf["segments"] if seg["vaddr"] == data_sec["addr"]]
        check(loads == [sym["_sidata"]], "_sidata does not match where .data is stored in flash")

    stack_room = top_of_ram - sym.get("_ebss", top_of_ram)
    check(stack_room >= MIN_STACK, f"only {stack_room} bytes left for the stack")
    ram_used = sym.get("_ebss", RAM[0]) - RAM[0]

    for name in FORBIDDEN:
        check(name not in sym, f"unexpected library function linked in: {name}")

    print(f"image: {image} bytes of flash ({100 * image / FLASH[1]:.2f}%), "
          f"{ram_used} bytes of RAM for variables, {stack_room} bytes left for the stack")
    print(f"vectors: {len(table)} entries, reset -> {table[1] & ~1:#010x}, "
          f"SysTick -> {table[15] & ~1:#010x}, USART2 -> {table[CORE_VECTORS + 38] & ~1:#010x}")
    if failures:
        for f in failures:
            print("FAIL:", f)
        sys.exit(1)
    print(f"firmware image: {checks} checks passed")


if __name__ == "__main__":
    main()
