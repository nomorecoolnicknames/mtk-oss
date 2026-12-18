# Style

- C11 and C++17, formatted with the `.clang-format` at the top (the AOSP settings: 4 spaces,
  100 columns). Run `tools/format.sh` before committing.
- Every file starts with `// SPDX-License-Identifier: Apache-2.0`.
- Comments explain behaviour and cite the specification (`SPEC.md §4.2`) or the kernel
  (`drivers/misc/mediatek/eccci/port_char.c:796`). They do not narrate how something was found.
- No device names, product names or absolute paths inside `components/`. Platform values come from
  `platform/`, device values from `devices/`.
- No blob bytes in the source. Tables that only exist inside a vendor binary are generated at build
  time by an extractor in `tools/` from the user's own binaries.
- Names: `snake_case` for C, the surrounding AOSP conventions for C++. Exported symbols keep the
  stock names and signatures, because other binaries link against them.
- Error paths return the same values as the stock binary; where a replacement deliberately differs
  (safety, data integrity), the difference is listed in the component's `SPEC.md` under
  "Deliberate differences".
