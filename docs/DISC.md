# Disc

The only supported disc is **Grand Theft Auto: San Andreas, PlayStation 2, USA, v1.03**.

- Boot executable: `SYSTEM.CNF` names `cdrom0:\SLUS_209.46;1`; the ELF's SHA-1 must be
  `f5f1965481d93dc1ff9d25a09ccc3fab0bede3bf` (checked by `tools/sa_disc.py` and at start-up).
- The ELF is stripped; the function map in `game/sa/functions.csv` was recovered by analysis (Ghidra, tools/).
- Eight `.NM` code overlays on the disc are loaded at run time (`tools/sa_overlays.py`, `src/game/sa_overlays.h`).
- `python3 tools/sa_disc.py check <iso>` verifies a disc image; nothing from the disc is stored in this repository.

## Making an image from your own disc

You need the original disc and a computer with a DVD drive (a USB DVD drive works; the PS2 disc is a DVD). Nothing here
is a download: the tools below are free programs you already know or your system has. The result must be one plain `.iso`
file of about 4.5 GB; the launcher checks it when you choose it ([Getting started](GETTING_STARTED.md)).

| System | How |
|---|---|
| Windows | In the launcher's **Disc** step, **Copy from a DVD drive**; or `python tools/rip_disc.py list`, then `python tools/rip_disc.py rip E: sa.iso` (E: is your drive). Free disc tools such as ImgBurn or AnyBurn also read a disc to an `.iso` file. |
| macOS | Unmount the disc without ejecting it (`diskutil unmount /Volumes/<name>`), find its device with `diskutil list` (a `/dev/diskN` of about 4.5 GB), then `sudo dd if=/dev/rdiskN of=sa.iso bs=2048`. Disk Utility's File > New Image > Image from the disc makes a `.cdr` that is a plain image: rename it to `.iso`. |
| Linux | `dd if=/dev/sr0 of=sa.iso bs=2048 status=progress` (your drive may be another device; `lsblk` lists it), or `ddrescue` for a scratched disc. |

A disc read that stops at a scratch is a bad copy: clean the disc and read it again. Check the result with
`python3 tools/sa_disc.py check sa.iso`. Only the USA v1.03 disc works. A `.bin` that is a plain image can be renamed to
`.iso`; `.cue`, raw 2352-byte `.bin`, `.chd`, `.cso` and archives must be converted first (the launcher says how when you
choose one). Never share the image.
