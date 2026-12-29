#!/usr/bin/env python3
"""Create a source-only transfer ZIP without build caches or generated data."""

from pathlib import Path
import argparse
import zipfile


PROJECT_ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIRS = ("src", "tests", "benchmarks", "scripts", "database", "config", "docs", "logs", ".github")
ROOT_FILES = ("README.md", "FIRST_RUN.md", "CMakeLists.txt", "docker-compose.yml",
              "compose.lab2.yml", "compose.lab4.yml", "compose.lab5.yml", ".dockerignore", ".gitignore", ".gitattributes")


def source_files():
    for name in ROOT_FILES:
        path = PROJECT_ROOT / name
        if path.is_file():
            yield path
    for name in SOURCE_DIRS:
        directory = PROJECT_ROOT / name
        for path in sorted(directory.rglob("*")):
            if path.is_symlink():
                raise ValueError(f"Source archive does not follow symlinks: {path}")
            if not path.is_file():
                continue
            relative = path.relative_to(PROJECT_ROOT)
            if "__pycache__" in relative.parts or path.suffix in {".pyc", ".pyo", ".log"}:
                continue
            if relative == Path("database/seed.sql"):
                continue
            if relative.parts[0] == "logs" and path.name != ".gitkeep":
                continue
            yield path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=PROJECT_ROOT.parent / "DentoBase-transfer.zip")
    args = parser.parse_args()
    output = args.output.resolve()
    if output == PROJECT_ROOT or PROJECT_ROOT in output.parents:
        parser.error("Write the transfer ZIP outside the source directory")
    files = list(source_files())
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for path in files:
            archive.write(path, Path(PROJECT_ROOT.name) / path.relative_to(PROJECT_ROOT))
    print(f"Transfer archive: {output}")
    print(f"Source files: {len(files)}; bytes: {output.stat().st_size}")


if __name__ == "__main__":
    main()
