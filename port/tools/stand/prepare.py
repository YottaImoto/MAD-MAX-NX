import re
import sys
from pathlib import Path

folder = Path(sys.argv[1])
for path in [*folder.rglob("*.h"), *folder.rglob("*.cpp")]:
    text = path.read_text()
    text = re.sub(r" noexcept([; {]|$)", r"\1", text, flags=re.M)
    path.write_text(text)


def edit(name: str, *pairs: tuple[str, str]) -> None:
    path = folder / name
    text = path.read_text()
    for old, new in pairs:
        assert text.count(old) >= 1, (name, old)
        text = text.replace(old, new, 1)
    path.write_text(text)


edit("dk_device.cpp",
     ("\tdiagAbortWithResult(MAKERESULT(359, result));", "\t__wrap__ZN2dk6detail10RaiseErrorE8DkResult(result);"),
     ('#include "dk_device.h"\n', '#include "dk_device.h"\nextern "C" [[noreturn]] void __wrap__ZN2dk6detail10RaiseErrorE8DkResult(DkResult result);\n'))
edit("dk_queue.cpp",
     ("using namespace dk::detail;\n", "using namespace dk::detail;\nextern \"C\" void stand_full(int ring);\n"),
     ("\twhile (!availableSize)\n", "\tif (!availableSize) stand_full(0);\n\twhile (!availableSize)\n"),
     ("\tdo\n\t{\n\t\twaitFenceRing(peek);\n", "\tdo\n\t{\n\t\tif (!peek) stand_full(1);\n\t\twaitFenceRing(peek);\n"),
     ("\tfence.m_type = DkFence::Internal;\n", "\tif (flush) stand_submitted();\n\tfence.m_type = DkFence::Internal;\n"),
     ("extern \"C\" void stand_full(int ring);\n", "extern \"C\" void stand_full(int ring);\nextern \"C\" void stand_submitted(void);\n"))
edit("maxwell/gpu_compute.cpp",
     ("using namespace dk::detail;\n", "using namespace dk::detail;\nextern \"C\" void stand_full(int ring);\n"),
     ("\tuint32_t jobId = m_curJob;\n", "\tstand_full(4);\n\tuint32_t jobId = m_curJob;\n"),
     ("\t\tusing ISC = C::InvalidateShaderCaches;\n\t\tw << CmdInline(Compute, WaitForIdle{}, 0);\n", "\t\tusing ISC = C::InvalidateShaderCaches;\n\t\tstand_full(3);\n\t\tw << CmdInline(Compute, WaitForIdle{}, 0);\n"))
edit("cmdbuf_writer.h",
     ('#include "maxwell/helpers.h"\n', '#include "maxwell/helpers.h"\nextern "C" void stand_over(const void *from, long over);\n'),
     ("\t\tbool m_dirty;\n", "\t\tbool m_dirty;\n\t\tmaxwell::CmdWord* m_limit = nullptr;\n"),
     ("\t\t\t\tm_cmdBuf->m_cmdPos = m_pos;\n", "\t\t\t\tif (m_limit && m_pos > m_limit) stand_over(__builtin_return_address(0), m_pos - m_limit);\n\t\t\t\tm_cmdBuf->m_cmdPos = m_pos;\n"),
     ("\t\t\t\tm_pos = pos = m_cmdBuf->requestCmdMem(size);\n\t\t\treturn pos;", "\t\t\t\tm_pos = pos = m_cmdBuf->requestCmdMem(size);\n\t\t\tm_limit = pos + size;\n\t\t\treturn pos;"))
