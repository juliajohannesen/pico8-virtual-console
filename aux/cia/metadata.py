"""Resolve, validate and render P8VC HOME Menu metadata.

This module is the single source of truth for the selected game's and
Starfall runtime's SMDH display metadata and the CIA RSF identity fields.

CLI subcommands:
  resolve --mode game|runtime ...
      Validate and normalize metadata, then print five lines in a fixed order:
        display_title, publisher, internal_title, product_code_full, unique_id
      Meson consumes these lines at configure time.

  rsf --template aux/cia/title.rsf.in --output game.rsf ...
      Render the CIA title RSF from the template with validated metadata.
"""
import argparse
import hashlib
import re
import sys
import unicodedata
from dataclasses import dataclass
from pathlib import Path


DEFAULT_GAME_DISPLAY_TITLE = "P8VC Game"
DEFAULT_PUBLISHER = "P8VC"
DEFAULT_INTERNAL_TITLE = "P8VCGame"
DEFAULT_PRODUCT_CODE = "P8VG"
DEFAULT_UNIQUE_ID = "0xF8C73"

RUNTIME_DISPLAY_TITLE = "P8VC Starfall"
RUNTIME_PUBLISHER = "P8VC"
RUNTIME_INTERNAL_TITLE = "P8VCRun"
RUNTIME_PRODUCT_CODE = "P8VR"
RUNTIME_UNIQUE_ID = "0xF8C72"

# SMDH strings are UTF-16 with a trailing NUL in a fixed-size field.
SMDH_SHORT_CAPACITY = 64
SMDH_SHORT_MAX_UNITS = SMDH_SHORT_CAPACITY - 1

PRODUCT_CODE_PREFIX = "CTR-H-"
PRODUCT_CODE_PREFIX_RE = re.compile(r"^ctr-h-", re.IGNORECASE)
PRODUCT_CODE_SUFFIX_RE = re.compile(r"^[A-Za-z0-9]{4}$")
INTERNAL_TITLE_RE = re.compile(r"^[A-Za-z0-9._ -]{1,64}$")
UNIQUE_ID_RE = re.compile(r"^(?:0[xX])?([0-9A-Fa-f]+)$")

COUNTER_UNIQUE_ID = 0xF8C71
RESERVED_UNIQUE_IDS = {
    COUNTER_UNIQUE_ID: "the restore counter slot",
    0xF8C72: "the P8VC Starfall runtime",
}


# Generated IDs stay in the 3DS "evaluation" range, which retail titles do not
# use. 0xF8C73 is the shared slot for builds without a generated ID.
GENERATED_UNIQUE_ID_FIRST = 0xF8000
GENERATED_UNIQUE_ID_LAST = 0xFEFFF


class MetadataError(ValueError):
    """Raised when a metadata value violates a HOME Menu/RSF rule."""


@dataclass(frozen=True)
class Metadata:
    """Validated metadata for one package."""

    display_title: str
    publisher: str
    internal_title: str
    product_code: str  # Four-character suffix, e.g. P8VG
    unique_id: str  # Canonical 0xXXXXX form

    @property
    def product_code_full(self):
        return PRODUCT_CODE_PREFIX + self.product_code

    @property
    def unique_id_value(self):
        return int(self.unique_id, 16)


def _utf16_units(text, field):
    try:
        return len(text.encode("utf-16-le")) // 2
    except UnicodeEncodeError as error:
        raise MetadataError(f"{field} must be valid Unicode text") from error


def validate_display_title(value, field="game_title"):
    if not value or not value.strip():
        raise MetadataError(f"{field} must not be empty")
    if any(not character.isprintable() for character in value):
        raise MetadataError(f"{field} must contain only printable characters (no control characters)")
    units = _utf16_units(value, field)
    if units > SMDH_SHORT_MAX_UNITS:
        raise MetadataError(
            f"{field} is too long for the SMDH short title: "
            f"{units} UTF-16 code units exceeds the limit of {SMDH_SHORT_MAX_UNITS}"
        )
    return value


def validate_publisher(value, field="game_publisher"):
    if not value or not value.strip():
        raise MetadataError(f"{field} must not be empty")
    if any(not character.isprintable() for character in value):
        raise MetadataError(f"{field} must contain only printable characters (no control characters)")
    units = _utf16_units(value, field)
    if units > SMDH_SHORT_MAX_UNITS:
        raise MetadataError(
            f"{field} is too long for the SMDH short title: "
            f"{units} UTF-16 code units exceeds the limit of {SMDH_SHORT_MAX_UNITS}"
        )
    return value


def validate_internal_title(value, field="game_internal_title"):
    if not value or not value.strip():
        raise MetadataError(f"{field} must not be empty")
    if len(value) > 64:
        raise MetadataError(f"{field} must be at most 64 characters (got {len(value)})")
    if not INTERNAL_TITLE_RE.fullmatch(value):
        raise MetadataError(
            f"{field} must contain only printable ASCII letters, digits, spaces, '.', '_' or '-' "
            "(RSF-safe characters)"
        )
    return value


def normalize_product_code(value, field="game_product_code"):
    if not value:
        raise MetadataError(
            f"{field} must not be empty; expected 4 ASCII alphanumeric characters "
            "after an optional CTR-H- prefix"
        )
    suffix = PRODUCT_CODE_PREFIX_RE.sub("", value, count=1)
    if not PRODUCT_CODE_SUFFIX_RE.fullmatch(suffix):
        raise MetadataError(
            f"{field} must be 4 ASCII alphanumeric characters after an optional CTR-H- prefix "
            f"(got {value!r})"
        )
    return suffix.upper()


def format_unique_id(number):
    return f"0x{number:05X}"


def _unique_id_number(value, field):
    if not value:
        raise MetadataError(f"{field} must not be empty; expected a hexadecimal ID such as 0xF8C73")
    match = UNIQUE_ID_RE.fullmatch(value)
    if not match:
        raise MetadataError(
            f"{field} must be a hexadecimal ID in range 0x00000..0xFFFFF (got {value!r})"
        )
    number = int(match.group(1), 16)
    if number > 0xFFFFF:
        raise MetadataError(
            f"{field} must be in range 0x00000..0xFFFFF (got {value})"
        )
    return number


def validate_unique_id(value, field="game_unique_id"):
    number = _unique_id_number(value, field)
    if number in RESERVED_UNIQUE_IDS:
        canonical = format_unique_id(number)
        raise MetadataError(
            f"{field} {canonical} is reserved for {RESERVED_UNIQUE_IDS[number]} and cannot be used"
        )
    return format_unique_id(number), number


def _identity_key(text):
    """Ignore case, spacing and Unicode compatibility differences."""
    return " ".join(unicodedata.normalize("NFKC", text).casefold().split())


def generate_unique_id(name, author=""):
    """Derive a stable CIA unique ID from the cart's name and author.

    Changing this algorithm changes the ID of every game, so rebuilt CIAs would
    install beside the old copy instead of updating it.
    """
    key = f"{_identity_key(name)}\0{_identity_key(author)}".encode("utf-8", "surrogatepass")
    span = GENERATED_UNIQUE_ID_LAST - GENERATED_UNIQUE_ID_FIRST + 1
    offset = int.from_bytes(hashlib.sha256(key).digest()[:8], "big") % span
    number = GENERATED_UNIQUE_ID_FIRST + offset
    while number in RESERVED_UNIQUE_IDS or number == int(DEFAULT_UNIQUE_ID, 16):
        number += 1
    return format_unique_id(number)


def generate_product_code(name):
    """Derive the four-character game ID from the cart's name (Celeste -> CELE).

    Short or non-Latin names are filled up from a hash of the name.
    """
    ascii_name = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode("ascii")
    letters = re.sub(r"[^A-Za-z0-9]", "", ascii_name).upper()[:4]
    digest = hashlib.sha256(_identity_key(name).encode("utf-8", "surrogatepass")).digest()
    alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    filler = "".join(alphabet[byte % len(alphabet)] for byte in digest[:4])
    return (letters + filler)[:4]


def resolve_game(
    game_title="",
    cia_title="",
    game_publisher=DEFAULT_PUBLISHER,
    game_internal_title=DEFAULT_INTERNAL_TITLE,
    game_product_code=DEFAULT_PRODUCT_CODE,
    game_unique_id=DEFAULT_UNIQUE_ID,
):
    if game_title != "":
        raw_display, display_field = game_title, "game_title"
    elif cia_title != "":
        raw_display, display_field = cia_title, "cia_title"
    else:
        raw_display, display_field = DEFAULT_GAME_DISPLAY_TITLE, "game_title"
    display_title = validate_display_title(raw_display, display_field)
    publisher = validate_publisher(game_publisher, "game_publisher")
    internal_title = validate_internal_title(game_internal_title, "game_internal_title")
    product_code = normalize_product_code(game_product_code, "game_product_code")
    unique_id, _ = validate_unique_id(game_unique_id, "game_unique_id")
    return Metadata(display_title, publisher, internal_title, product_code, unique_id)


def resolve_runtime():
    display_title = validate_display_title(RUNTIME_DISPLAY_TITLE, "runtime display title")
    publisher = validate_publisher(RUNTIME_PUBLISHER, "runtime publisher")
    internal_title = validate_internal_title(RUNTIME_INTERNAL_TITLE, "runtime internal title")
    product_code = normalize_product_code(RUNTIME_PRODUCT_CODE, "runtime product code")
    # Starfall owns the reserved 0xF8C72 slot; other reserved IDs remain invalid.
    number = _unique_id_number(RUNTIME_UNIQUE_ID, "runtime unique id")
    if number != 0xF8C72:
        raise MetadataError("runtime unique id must be the fixed P8VC Starfall slot 0xF8C72")
    unique_id = format_unique_id(number)
    return Metadata(display_title, publisher, internal_title, product_code, unique_id)


def resolve_metadata(mode="game", **options):
    if mode == "game":
        return resolve_game(**options)
    if mode == "runtime":
        return resolve_runtime()
    raise MetadataError(f"unknown metadata mode: {mode!r}")


def render_rsf(template, metadata):
    """Populate title.rsf.in placeholders using validated metadata."""
    if isinstance(template, (str, Path)):
        text = Path(template).read_text(encoding="utf-8")
    else:
        text = template
    replacements = {
        "@TITLE@": metadata.internal_title,
        "@PRODUCT_CODE@": metadata.product_code_full,
        "@UNIQUE_ID@": metadata.unique_id,
    }
    for placeholder, value in replacements.items():
        text = text.replace(placeholder, value)
    unresolved = sorted(set(re.findall(r"@[A-Z_]+@", text)))
    if unresolved:
        raise MetadataError(
            "unresolved placeholders in RSF template: " + ", ".join(unresolved)
        )
    return text


def write_rsf(template, output, metadata):
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(render_rsf(template, metadata), encoding="utf-8")


def _add_metadata_arguments(parser):
    parser.add_argument("--mode", choices=("game", "runtime"), default="game")
    parser.add_argument("--game-title", default="")
    parser.add_argument("--cia-title", default="")
    parser.add_argument("--game-publisher", default=DEFAULT_PUBLISHER)
    parser.add_argument("--game-internal-title", default=DEFAULT_INTERNAL_TITLE)
    parser.add_argument("--game-product-code", default=DEFAULT_PRODUCT_CODE)
    parser.add_argument("--game-unique-id", default=DEFAULT_UNIQUE_ID)


def _metadata_from_args(args):
    if args.mode == "runtime":
        return resolve_runtime()
    return resolve_game(
        game_title=args.game_title,
        cia_title=args.cia_title,
        game_publisher=args.game_publisher,
        game_internal_title=args.game_internal_title,
        game_product_code=args.game_product_code,
        game_unique_id=args.game_unique_id,
    )


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    commands = parser.add_subparsers(dest="command", required=True)

    resolve_command = commands.add_parser("resolve", help="validate and print resolved metadata")
    _add_metadata_arguments(resolve_command)

    rsf_command = commands.add_parser("rsf", help="render the CIA title RSF template")
    _add_metadata_arguments(rsf_command)
    rsf_command.add_argument(
        "--template", type=Path, default=Path(__file__).with_name("title.rsf.in")
    )
    rsf_command.add_argument("--output", type=Path)

    args = parser.parse_args(argv)
    try:
        metadata = _metadata_from_args(args)
        if args.command == "resolve":
            lines = [
                metadata.display_title,
                metadata.publisher,
                metadata.internal_title,
                metadata.product_code_full,
                metadata.unique_id,
            ]
            sys.stdout.write("\n".join(lines) + "\n")
        else:
            text = render_rsf(args.template, metadata)
            if args.output:
                args.output.parent.mkdir(parents=True, exist_ok=True)
                args.output.write_text(text, encoding="utf-8")
            else:
                sys.stdout.write(text)
    except (MetadataError, OSError) as error:
        print(f"metadata.py: error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
