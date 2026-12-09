#!/usr/bin/env python3
import argparse
import filecmp
import os
from pathlib import Path
import shutil
import tempfile


SOURCE = Path(__file__).resolve().parents[1]
PLUGINS = ("droidcraft", "flare", "json", "lot", "lua", "replicaisland", "tengine", "tmw")
CONFIG = {
    "TileZed": ("Curbs", "Edges", "Fences", "LuaTools", "Rearrange", "RearrangeGrid",
                "RoomNames", "RoomTone", "TileProperties", "Tilesets"),
    "TileZed/src/tiled/BuildingEditor": ("BuildingFurniture", "BuildingTemplates",
                                         "BuildingTiles", "TMXConfig"),
    "WorldEd": ("Blends", "MapBaseXML", "MapToPNG", "Roads", "Rules", "WorldDefaults"),
}


def tree(directory, destination):
    return [(p, destination / p.relative_to(directory)) for p in directory.rglob("*") if p.is_file()]


def install(source, destination, mode, replacements=()):
    if not replacements and destination.is_file() and filecmp.cmp(source, destination, shallow=False):
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as temporary:
        name = temporary.name
    try:
        if replacements:
            data = source.read_bytes()
            for before, after in replacements:
                data = data.replace(before, after)
            Path(name).write_bytes(data)
        else:
            shutil.copyfile(source, name)
        os.chmod(name, mode)
        os.replace(name, destination)
    finally:
        Path(name).unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description="Install the native Linux editors and their data.")
    parser.add_argument("tilezed_build", type=Path)
    parser.add_argument("worlded_build", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    tilezed, worlded, dest = (p.resolve() for p in
                              (args.tilezed_build, args.worlded_build, args.destination))
    for directory in (SOURCE, tilezed, worlded):
        if dest == directory or directory in dest.parents or dest in directory.parents:
            parser.error("Use a deployment directory separate from the source and compiler outputs.")
    if (dest / "bin/TileZed.exe").exists():
        parser.error("Use a separate directory for the Windows and Linux installations.")

    programs = [(tilezed / n, dest / "bin" / n) for n in
                ("TileZed", "BuildingEd", "automappingconverter", "tmxviewer")]
    programs.append((worlded / "PZWorldEd", dest / "bin/PZWorldEd"))
    libraries = [(build / "lib" / name, dest / "lib" / name) for build, name in
                 ((tilezed, "libtiled.so.1"), (tilezed, "libzlib1.so.1"), (worlded, "libworlded.so.1"))]
    for plugin in PLUGINS:
        relative = Path("plugins/tiled") / f"lib{plugin}.so"
        libraries.append((tilezed / relative, dest / relative))

    data = [(SOURCE / name, dest / name) for name in
            ("AUTHORS.txt", "BUILDING.md", "DOCUMENTATION.md", "FEATURE_PROVENANCE.md",
             "README.md", "RELEASE_CHANGELOG.md", "SOURCE-OFFER.txt", "THIRD_PARTY_NOTICES.txt",
             "UPSTREAM-HISTORY.md")]
    data.append((SOURCE / "COPYING", dest / "COPYING.txt"))
    for relative in ("docs", "licenses", "tools/DirectMapPreview/example", "tools/TileDefs"):
        data.extend(tree(SOURCE / relative, dest / relative))
    data.extend(tree(SOURCE / "TileZed/src/tiled/BuildingEditor/manual", dest / "docs/BuildingEd"))
    for ts in (SOURCE / "TileZed/translations").glob("tiled_*.ts"):
        relative = Path("translations") / ts.with_suffix(".qm").name
        data.append((tilezed / relative, dest / relative))
    defaults = tree(SOURCE / "TileZed/brushes", dest / "brushes")
    defaults.extend(tree(SOURCE / "TileZed/lua", dest / "lua"))
    for directory, names in CONFIG.items():
        defaults.extend((SOURCE / directory / (n + ".txt"), dest / "config" / (n + ".txt")) for n in names)

    for src, _ in programs + libraries + data + defaults:
        if not src.is_file():
            parser.error(f"Missing required file: {src}")
    for src, _ in programs + libraries:
        with src.open("rb") as binary:
            if binary.read(4) != b"\x7fELF":
                parser.error(f"Expected a Linux ELF binary: {src}")

    manual = b"TileZed/src/tiled/BuildingEditor/manual/"
    links = {
        "DOCUMENTATION.md": [(b"](" + manual, b"](docs/BuildingEd/")],
        "docs/index.html": [(b'href="../' + manual, b'href="BuildingEd/')],
        "docs/TileZed/PZToolsGuide.html": [(b'href="../../' + manual, b'href="../BuildingEd/')],
        "docs/TileZed/LuaScripting.html": [(b'href="../../' + manual, b'href="../BuildingEd/')],
    }
    for src, target in programs:
        install(src, target, 0o755)
    for src, target in libraries + data:
        install(src, target, 0o644, links.get(target.relative_to(dest).as_posix(), ()))
    for src, target in defaults:
        if not target.exists():
            install(src, target, 0o644)
    for name in ("settings", "themes"):
        (dest / name).mkdir(exist_ok=True)


if __name__ == "__main__":
    main()
