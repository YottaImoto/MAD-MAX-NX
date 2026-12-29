import struct
from collections.abc import Iterator
from dataclasses import dataclass

MARK, PAGES_AT, FIXUPS_AT = b"\x79\x0A\0\0", 0x10, 0x18
PAGE, FIXUPS, FIXUP, LISTED, ITEM = struct.Struct("<3I"), struct.Struct("<3I"), struct.Struct("<2HI"), struct.Struct("<QI4x"), struct.Struct("<QQ")
LISTED_COUNT, LISTED_AT, BODY_AT = 0x12, 0x14, 0x20


@dataclass(frozen=True)
class Item:
    kind: str
    name: str
    at: int


class Pak:
    def __init__(self, data: bytes) -> None:
        self.data = bytearray(data)
        pages, table = struct.unpack_from("<2I", data, PAGES_AT)
        self.pages = [PAGE.unpack_from(data, table + PAGE.size * k)[0] for k in range(pages)]
        self.listed = [struct.unpack_from("<H", data, page + LISTED_COUNT)[0] for page in self.pages]
        self.bind()

    @staticmethod
    def holds(data: bytes) -> bool:
        return data[:4] == MARK

    def bind(self) -> None:
        count, table = struct.unpack_from("<2I", self.data, FIXUPS_AT)
        self.bound = set()
        for k in range(count):
            _, first, several = FIXUPS.unpack_from(self.data, table + FIXUPS.size * k)
            for page, target, offset in FIXUP.iter_unpack(self.data[first:first + FIXUP.size * several]):
                at = self.pages[page] + offset
                struct.pack_into("<Q", self.data, at, self.pages[target] + self.long(at))
                self.bound.add(at)

    def word(self, at: int) -> int:
        return struct.unpack_from("<I", self.data, at)[0]

    def half(self, at: int) -> int:
        return struct.unpack_from("<H", self.data, at)[0]

    def long(self, at: int) -> int:
        return struct.unpack_from("<Q", self.data, at)[0]

    def pointer(self, at: int) -> int:
        return self.long(at) if at in self.bound else 0

    def text(self, at: int) -> str:
        return self.data[at:self.data.index(0, at)].decode("latin1")

    def items(self) -> Iterator[Item]:
        for page, count in zip(self.pages, self.listed):
            for k in range(count):
                _, offset = LISTED.unpack_from(self.data, page + LISTED_AT + LISTED.size * k)
                name, kind = ITEM.unpack_from(self.data, page + offset)
                yield Item(self.text(page + kind), self.text(page + name), page + offset + BODY_AT)
