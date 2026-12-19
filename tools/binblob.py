"""Write packed little-endian .bin data blobs with tiny GNU assembler .S symbol wrappers."""
from pathlib import Path
import struct


class BlobWriter:
    def __init__(self, name, comment=None):
        self.name = name
        self.comment = comment
        self.buf = bytearray()
        self.symbols = []  # (symbol_name, byte_offset)

    def align(self, n):
        rem = len(self.buf) % n
        if rem:
            self.buf.extend(b"\x00" * (n - rem))

    def mark(self, symbol, align=4):
        if align > 1:
            self.align(align)
        off = len(self.buf)
        self.symbols.append((symbol, off))
        return off

    def add_bytes(self, symbol, data, align=1):
        self.mark(symbol, align)
        self.buf.extend(data)

    def add_u32(self, symbol, value):
        self.mark(symbol, 4)
        self.buf.extend(struct.pack("<I", value))

    def add_i32(self, symbol, value):
        self.mark(symbol, 4)
        self.buf.extend(struct.pack("<i", value))

    def add_array(self, symbol, fmt, items, align=4, count_symbol=None):
        self.mark(symbol, align)
        packer = struct.Struct(fmt)
        for item in items:
            self.buf.extend(packer.pack(*item))
        if count_symbol is not None:
            self.add_i32(count_symbol, len(items))

    def add_raw_struct(self, symbol, fmt, values, align=4):
        self.mark(symbol, align)
        self.buf.extend(struct.pack(fmt, *values))

    def write(self, out_dir):
        out_dir = Path(out_dir)
        bin_path = out_dir / f"{self.name}.bin"
        asm_path = out_dir / f"{self.name}.S"
        bin_path.write_bytes(self.buf)

        lines = []
        if self.comment:
            for line in self.comment.splitlines():
                lines.append(f"/* {line} */")
        lines.append(f'.section .rodata.{self.name},"a",%progbits')
        lines.append(".balign 8")
        lines.append(f"_{self.name}_blob:")
        lines.append(f'.incbin "{self.name}.bin"')
        lines.append("")
        for sym, off in self.symbols:
            lines.append(f".global {sym}")
            lines.append(f".set {sym}, _{self.name}_blob + 0x{off:x}")
        lines.append("")
        lines.append('.section .note.GNU-stack,"",%progbits')
        asm_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return bin_path, asm_path
