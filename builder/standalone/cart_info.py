#!/usr/bin/env python3
"""Describe a PICO-8 cartridge without running it.

Prints one UTF-8 JSON object with the cartridge's title, developer, derived
internal title, product code and unique ID, and HOME Menu icon availability. When the cartridge has bundled
artwork (a __label__/PNG label or the Starfall emblem), the same 48x48 icon the
CIA build uses is written to --icon-out; otherwise no icon file is written.
"""

import argparse
import json
from pathlib import Path
import re
import sys
import unicodedata

sys.dont_write_bytecode = True

SOURCE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOURCE_ROOT / "compiler"))
sys.path.insert(0, str(SOURCE_ROOT / "aux" / "cia"))

import p8 as cart_compiler  # noqa: E402
import metadata as cia_metadata  # noqa: E402
import presentation as home  # noqa: E402
from pico_defs import from_p8str  # noqa: E402


SMDH_MAX_UNITS = cia_metadata.SMDH_SHORT_MAX_UNITS
INTERNAL_TITLE_MAX = 64
DEFAULT_INTERNAL_TITLE = "P8VCGame"
DEFAULT_PUBLISHER = "P8VC"

AUTHOR_PREFIX_RE = re.compile(
    r"^(?:(?:made\s+by|author|by)(?=\s|:|$)\s*:?\s*|\(c\)\s*:?\s*|©\s*)",
    re.IGNORECASE,
)
URL_ONLY_RE = re.compile(r"^(?:(?:[a-z][a-z0-9+.-]*://|www\.)\S+)$", re.IGNORECASE)
LUA_KEYWORD_START_RE = re.compile(
    r"^(?:local|function|if|elseif|else|for|while|repeat|until|return|do|then|end|break|goto)\b"
)
LUA_ASSIGNMENT_RE = re.compile(
    r"(?:^|[\s(,;])[A-Za-z_][A-Za-z0-9_.:]*(?:\s*,\s*[A-Za-z_][A-Za-z0-9_.:]*)*\s*=(?!=)"
)
LUA_CALL_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_.:]*\([^)]*\)")
LUA_OPERATOR_RE = re.compile(r"(?:==|~=|<=|>=|\.\.|::|->|\+=|-=|\*=|/=|%=)")


class CartInfoError(RuntimeError):
    pass


def clean_text(text):
    """Collapse whitespace and replace non-printable characters with spaces."""
    return " ".join("".join(ch if ch.isprintable() else " " for ch in text).split())


def truncate_smdh(text, max_units=SMDH_MAX_UNITS):
    """Trim to SMDH UTF-16 capacity without splitting a surrogate pair."""
    text = clean_text(text)
    data = text.encode("utf-16-le")
    if len(data) > 2 * max_units:
        data = data[: 2 * max_units]
        text = data.decode("utf-16-le", "ignore")
    return text.rstrip()


def title_case_if_lower(text):
    if any(ch.isupper() for ch in text):
        return text
    return re.sub(r"(?<!\S)([^\W\d_])", lambda match: match.group(1).upper(), text)


def parse_title_line(line):
    text = clean_text(line)
    if not text:
        return ""
    start = 0
    while start < len(text) and not text[start].isalnum():
        start += 1
    if start >= len(text):
        return ""
    end = len(text) - 1
    while end >= start and not text[end].isalnum() and text[end] not in "!?)":
        end -= 1
    if end < start:
        return ""
    kept = clean_text(text[start:end + 1])
    if not kept:
        return ""
    return truncate_smdh(title_case_if_lower(kept))


def looks_like_lua_or_url(text):
    if URL_ONLY_RE.fullmatch(text):
        return True
    if text.startswith("--") or text.startswith("#include"):
        return True
    if LUA_KEYWORD_START_RE.match(text):
        return True
    if LUA_ASSIGNMENT_RE.search(text):
        return True
    if LUA_CALL_RE.search(text):
        return True
    if LUA_OPERATOR_RE.search(text):
        return True
    if any(ch in text for ch in ";{}"):
        return True
    if re.match(r"^_(?:init|update|update60|draw)\b", text):
        return True
    return False


def parse_developer_line(line):
    text = clean_text(line)
    if not text:
        return ""
    text = AUTHOR_PREFIX_RE.sub("", text, count=1).strip()
    if not text:
        return ""
    if looks_like_lua_or_url(text):
        return ""
    return truncate_smdh(text)


def derive_internal_title(title):
    if not title:
        return DEFAULT_INTERNAL_TITLE
    decomposed = unicodedata.normalize("NFKD", title)
    ascii_text = decomposed.encode("ascii", "ignore").decode("ascii")
    ascii_text = ascii_text.replace("'", "").replace("’", "")
    words = re.sub(r"[^A-Za-z0-9]+", " ", ascii_text).split()
    candidate = "".join(words)[:INTERNAL_TITLE_MAX]
    if not candidate:
        return DEFAULT_INTERNAL_TITLE
    try:
        return cia_metadata.validate_internal_title(candidate)
    except cia_metadata.MetadataError:
        return DEFAULT_INTERNAL_TITLE


def cart_metadata(cart):
    lines = from_p8str(cart.title).split("\n")
    title_source = lines[0] if lines else ""
    developer_source = lines[1] if len(lines) > 1 else ""
    title = parse_title_line(title_source)
    if title:
        try:
            title = cia_metadata.validate_display_title(title)
        except cia_metadata.MetadataError:
            title = ""
    developer = parse_developer_line(developer_source)
    if developer:
        try:
            developer = cia_metadata.validate_publisher(developer)
        except cia_metadata.MetadataError:
            developer = ""
    internal_title = derive_internal_title(title)
    return title, developer, internal_title


def cart_name(title, cart_path):
    """Name used for generated IDs: the cart's title, else its file name."""
    return title or re.sub(r"(?:\.p8)?(?:\.png)?$", "", Path(cart_path).name, flags=re.IGNORECASE)


def cart_artwork(cart):
    """Return (PIL image or None, source string) using the build's rules."""
    label = getattr(cart, "label", None)
    has_label = label is not None and any(label.array)
    art = home.cart_label_art(cart)
    if art is None:
        return None, "none"
    return art, "label" if has_label else "emblem"


def read_cart(path):
    path = Path(path)
    try:
        raw = path.read_bytes()
    except OSError as error:
        raise CartInfoError(f"could not read cartridge {path}: {error.strerror or error}") from error
    if not path.is_file():
        raise CartInfoError(f"cartridge is not a regular file: {path}")
    try:
        return cart_compiler.read_cart_source(path, raw, lambda _include: None)
    except Exception as error:
        message = " ".join(str(error).split()) or error.__class__.__name__
        raise CartInfoError(message) from error


def describe(cart_path, icon_out=""):
    cart = read_cart(cart_path)
    title, developer, internal_title = cart_metadata(cart)
    name = cart_name(title, cart_path)
    art, source = cart_artwork(cart)
    icon = art is not None
    if icon and icon_out:
        out_path = Path(icon_out)
        try:
            out_path.parent.mkdir(parents=True, exist_ok=True)
            home.render_final_icon(art).save(str(out_path), format="PNG")
        except Exception as error:
            message = " ".join(str(error).split()) or error.__class__.__name__
            raise CartInfoError(f"could not write icon {out_path}: {message}") from error
    return {
        "title": title,
        "developer": developer,
        "internal_title": internal_title,
        "product_code": cia_metadata.generate_product_code(name),
        "unique_id": cia_metadata.generate_unique_id(name, developer),
        "icon": icon,
        "icon_source": source,
    }


class OneLineArgumentParser(argparse.ArgumentParser):
    def error(self, message):
        raise CartInfoError(message)


def write_stderr_line(message):
    line = "cart_info: " + " ".join(str(message).split())
    data = (line + "\n").encode("utf-8", "replace")
    stream = getattr(sys.stderr, "buffer", None)
    if stream is not None:
        stream.write(data)
        stream.flush()
    else:
        sys.stderr.write(line + "\n")
        sys.stderr.flush()


def main(argv=None):
    parser = OneLineArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cart", required=True)
    parser.add_argument("--icon-out", default="", help="write the 48x48 HOME Menu icon here when available")
    try:
        args = parser.parse_args(argv)
        info = describe(args.cart, args.icon_out)
        data = json.dumps(info, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
        stream = getattr(sys.stdout, "buffer", None)
        if stream is not None:
            stream.write(data)
            stream.flush()
        else:
            sys.stdout.write(data.decode("utf-8"))
            sys.stdout.flush()
    except Exception as error:
        write_stderr_line(error)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
