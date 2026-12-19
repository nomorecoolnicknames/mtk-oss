# Build-time tools

The scripts in this directory run on the build host (or in the test
environment) to read the user's stock vendor binaries.  They are not used by
the phone at run time.

- `mtkoss_elf.py` is a small standard-library ELF reader that replaces the
  slice of pyelftools the extractors used.
- `mtkoss_thumb.py` is a small standard-library Thumb/Thumb-2 decoder that
  replaces capstone in the four generators that disassemble stock code
  (`fm-extract.py`, `gps-extract.py`, `graphics-aux-table.py`,
  `media-extract.py`).  It decodes only the encodings listed below; anything
  else raises `UnsupportedInstruction`.  Generators that scan a whole section
  use `ThumbDecoder(skipdata=True)`, which turns an unsupported encoding into
  a length-preserving `.byte` pseudo-instruction.

The decoder implements Thumb and Thumb-2 only; none of the generators needs
ARM state.  Each encoding in `mtkoss_thumb.py` cites the ARM Architecture
Reference Manual, ARMv7-A and ARMv7-R edition (DDI 0406C), sections A7.7.2
(16-bit Thumb), A7.7.3 (32-bit Thumb) and A7.7.4 (modified immediate
constants).

## Instructions each generator needs

The names below are the capstone-style mnemonics the generators test.  The
parenthesised forms are the encodings present in the stock libraries.

### `fm-extract.py` (`CUST_get_cfg`)

Decodes the whole function until `pop ... pc`:

- data/control: `add` (SP immediate, high register `add Rd, pc`), `adds`
  (imm8, imm3/register), `cmp` (imm8, register), `mov` (high register),
  `movs` (imm8), `movw`, `mov.w` (modified immediate), `mvn` (modified
  immediate), `sub` (SP immediate), `b`, `beq`, `beq.w`, `bne`, `cbz`,
  `cbnz`, `blx` (32-bit immediate)
- stack: `push` (16-bit), `pop` (16-bit)
- load/store: `ldr` (PC literal, word immediate, register offset, SP
  relative), `ldrsh.w` (immediate12), `str` (word immediate, SP relative),
  `strh` (halfword immediate), `strh.w` (immediate12)

### `gps-extract.py` (full `.text` scan)

The scan looks for calls to `property_get` and `strcmp` through the PLT and
resolves the `strcmp` argument:

- branches: `bl`, `blx` (32-bit immediate target from the PLT), plus 16-bit
  `blx` register forms so a register-indirect call is not mistaken for a PLT
  call
- address and string setup: `add`/`add.w` (PC operand), `ldr`/`ldr.w`
  (PC-relative literal)
- the IT/ITx.y prefixes and their conditional-mnemonic suffixes, so the
  scan's mnemonics and instruction boundaries match the stock stream

Every other encoding in `.text` is only consumed for its length by the
skipdata path; the generator never inspects its mnemonic.

### `graphics-aux-table.py` (`GuiExtAuxIsSupportFormat`)

Decodes the executed path of the function with operand details:

- `adc.w` (register), `add.w` (modified immediate), `adds` (imm8),
  `bic` (modified immediate), `cmp` (imm8, register), `movs` (imm8),
  `movw`, `rsbs.w` (modified immediate), `sub.w` (modified immediate),
  `subs` (imm3 and imm8)
- `ldr` (PC literal, word immediate, register offset), `ldrsb` (register
  offset)
- `beq`, `bls`, `bx`, `cbz`

### `media-extract.py` (`.init_array` initializers)

Decodes each initializer until `pop ... pc`, `bx lr` or `b`/`b.w`:

- `add` (high register/PC, SP immediate), `add.w` (modified immediate),
  `adds`, `mov` (high register), `movs` (imm8), `mov.w` (modified
  immediate), `nop`/`nop.w`, `mvn`/`mvn.w`, `sub` (SP immediate),
  `sub`/`subs`/`sub.w`
- `push`, `push.w` (`STMDB sp!`), `pop.w` (`LDM sp!`)
- `ldr` (PC literal, word immediate, register offset, SP relative),
  `ldr.w` (PC-relative literal, immediate12), `str` (word immediate, SP
  relative), `str.w` (immediate12)
- `blx` (32-bit immediate), `b`, `b.w`, `bx`/`bx.w`

### `camera-extract.py` (tables and constants, not code)

Reads the sensor table out of the phone's `libcameracustom.so` (`SensorList`) and, from the `.text`
of `libcam.halsensor.so`, `libcamdrv.so` and `libimageio_plat_drv.so`, every camera `_IOC()` value,
whether the compiler emitted it as a 32-bit literal or as the immediate of a `MOVW`. It generates
`camera_stock_list.h` and `camera_stock_ioctls.h` for the camera component's tests. A value found in a
library means the constant is in its code, not that the library sends it; the tests use it that way.

## Proof

`tools/tests/elf_compat.sh` proves `mtkoss_elf.py` against pyelftools and
runs all extractors from the pre-mtkoss_elf commit against the current tree.
`tools/tests/thumb_compat.sh` proves `mtkoss_thumb.py` against capstone and
runs the four generators from the pre-mtkoss_thumb commit against the current
tree.  pyelftools and capstone are needed by those comparison scripts only.
