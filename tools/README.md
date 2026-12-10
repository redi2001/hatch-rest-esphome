# Analysis helpers

For reading a stock firmware image ([methodology](../docs/methodology.md)). Needs `pip install -r requirements.txt`.

| Script | For |
|---|---|
| `split_segments.py`, `mem.py` | split an app image into its load segments; read words at a virtual address |
| `dis.py`, `dd.py` | disassemble the image into an annotated listing; collapse the triplicated stores in it |
| `xr.py`, `q.py`, `nm.py`, `fof.py` | index the listing (calls, names from strings); query it; dump one function; find the function holding an address |
| `img2elf.py`, `ghidra/ExportDecomp.java` | make an ELF for a decompiler; export Ghidra's decompile headless |
