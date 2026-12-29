from iced_x86 import Register

NAMES = ("rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi") + tuple(f"r{i}" for i in range(8, 16))
ARGUMENTS = ("rdi", "rsi", "rdx", "rcx", "r8", "r9")
RESULTS = ("rax", "rdx", "x0", "x1")
PASSED = (*ARGUMENTS, *(f"x{i}" for i in range(8)))
CALLER_SAVED = ("rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11")
VECTORS = tuple(f"x{i}" for i in range(16))
UPPERS = tuple(f"y{i}" for i in range(16))

_64 = ("RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI") + tuple(f"R{i}" for i in range(8, 16))
_32 = ("EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI") + tuple(f"R{i}D" for i in range(8, 16))
_16 = ("AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI") + tuple(f"R{i}W" for i in range(8, 16))
_8 = ("AL", "CL", "DL", "BL", "SPL", "BPL", "SIL", "DIL") + tuple(f"R{i}L" for i in range(8, 16))

GENERAL = {}
for _width, _names in ((64, _64), (32, _32), (16, _16), (8, _8)):
    for _name, _full in zip(_names, NAMES):
        GENERAL[getattr(Register, _name)] = (_full, _width)
HIGH = {getattr(Register, n): f for n, f in (("AH", "rax"), ("CH", "rcx"), ("DH", "rdx"), ("BH", "rbx"))}
XMM = {getattr(Register, f"XMM{i}"): i for i in range(16)}
YMM = {getattr(Register, f"YMM{i}"): i for i in range(16)}
WIDEST = {getattr(Register, f"ZMM{i}"): i for i in range(16)}


def owner(register: int) -> str | None:
    if register in GENERAL:
        return GENERAL[register][0]
    if register in HIGH:
        return HIGH[register]
    if register in XMM:
        return f"x{XMM[register]}"
    if register in YMM:
        return f"x{YMM[register]}"
    if register in WIDEST:
        return f"x{WIDEST[register]}"
    return None
