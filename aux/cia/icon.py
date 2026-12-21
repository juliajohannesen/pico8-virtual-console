"""Normalize a custom HOME Menu icon to a 48x48 PNG.

Uses Pillow and runs through the same renderer as presentation.py (the
devkitpro container's Python when Toolbx is available). This icon is used by
the selected-game CIA HOME Menu entry only; the 3DSX/HBL icon remains the
generated project cartridge icon from aux/ctr/icon.py.
"""
import argparse
import os
import sys
from pathlib import Path


ICON_SIZE = 48


class IconError(RuntimeError):
    """Raised when the custom HOME Menu icon cannot be normalized."""


def normalize_icon(source, destination):
    try:
        from PIL import Image
    except ImportError as error:
        raise IconError(
            "Pillow is required to normalize a custom game_icon; "
            "run through the devkitpro toolbox Python"
        ) from error

    source = Path(source)
    destination = Path(destination)
    if not source.is_file():
        raise IconError(f"custom icon not found: {source}")

    try:
        with Image.open(source) as image:
            image.load()
            if image.mode in ("RGBA", "LA", "PA") or "transparency" in image.info:
                working = image.convert("RGBA")
            else:
                working = image.convert("RGB")
            resampling = getattr(Image, "Resampling", Image)
            normalized = working.resize((ICON_SIZE, ICON_SIZE), resampling.LANCZOS)
    except Exception as error:
        raise IconError(f"cannot decode custom icon {source}: {error}") from error

    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_name(f".{destination.name}.tmp-{os.getpid()}")
    try:
        normalized.save(temporary, format="PNG")
        os.replace(temporary, destination)
    except Exception as error:
        raise IconError(f"cannot write normalized icon {destination}: {error}") from error
    finally:
        try:
            temporary.unlink()
        except FileNotFoundError:
            pass
    return destination


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="source custom icon image")
    parser.add_argument("destination", type=Path, help="48x48 PNG output")
    args = parser.parse_args(argv)
    print("P8VC_PROGRESS cia.custom-icon", flush=True)
    try:
        normalize_icon(args.source, args.destination)
    except (IconError, OSError) as error:
        print(f"icon.py: error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
