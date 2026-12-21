"""Test-only converter from PICO-8 Lua syntax to Lua 5.1 for the reference harness."""
import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys
import tempfile


@dataclass
class Token:
    text: str
    line: int
    start: int
    end: int
    prefix: str = ""
    suffix: str = ""


# Long strings and long comments use matching levels of '='.
TOKEN = re.compile(r"""
    (?P<space>\s+)
  | (?P<long>(?:--)?\[(?P<level>=*)\[)
  | (?P<comment>(?:--|//)[^\n]*)
  | "(?:\\.|[^"\\\n])*" | '(?:\\.|[^'\\\n])*'
  | 0[xX][\da-fA-F]+(?:\.(?!\.)[\da-fA-F]+)? | 0[bB][01]+(?:\.(?!\.)[01]+)?
  | (?:\d+\.(?!\.)\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?
  | (?:<<>|>><|>>>|<<|>>|\^\^|[&|])=?
  | [a-zA-Z_]\w* | \.\.\.|\.\.=|\.\.|[+*/%^!=<>~\\-]= | .
""", re.VERBOSE | re.DOTALL)
NAME = re.compile(r"[a-zA-Z_]\w*")
KEYWORDS = set("and break do else elseif end false for function if in local nil not or repeat return then true until while".split())
PRECEDENCE = {
    "or": 1, "and": 2, "==": 3, "~=": 3, "<": 3, ">": 3, "<=": 3, ">=": 3,
    "|": 4, "^^": 5, "&": 6, "<<": 7, ">>": 7, ">>>": 7, "<<>": 7, ">><": 7,
    "..": 8, "+": 9, "-": 9, "*": 10, "/": 10, "%": 10, "\\": 10, "^": 12,
}
BITS = {"&": "band", "|": "bor", "^^": "bxor", "<<": "shl", ">>": "shr",
        ">>>": "lshr", "<<>": "rotl", ">><": "rotr"}
READS = {"@": "peek", "%": "peek2", "$": "peek4", "~": "__p8bits.bnot"}
COMPOUND = {"+=", "-=", "*=", "/=", "%=", "^=", "..=", "\\="} | {op+"=" for op in BITS}


def literal(text):
    """Decode a binary or hexadecimal 16.16 bit pattern."""
    base = 2 if text[1].lower() == "b" else 16
    digits = 16 if base == 2 else 4
    whole, _, fraction = text[2:].partition(".")
    integer = int(whole[-digits:], base)
    if integer >= 32768:
        integer -= 65536
    value = integer + int(fraction[:digits].ljust(digits, "0"), base) / 65536
    result = str(int(value)) if value.is_integer() else str(value)
    return f"({result})" if value < 0 else result


def lex(source, line, comments):
    pos = 0
    while pos < len(source):
        match = TOKEN.match(source, pos)
        end = match.end()
        text = match[0]
        if match["long"]:
            close = "]" + match["level"] + "]"
            stop = source.find(close, end)
            if stop < 0:
                raise ValueError(f"{line}: unterminated long string or comment")
            end = stop + len(close)
            text = source[pos:end]
        if text in ("'", '"'):
            raise ValueError(f"{line}: unterminated string")
        if text.startswith("//"):
            comments.append(pos)
        if not match["space"] and not text.startswith(("--", "//")):
            if text == "!=":
                text = "~="
            yield Token(text, line, pos, end)
        line += text.count("\n")
        pos = end
    yield Token("", line, pos, pos)


class Parser:
    """Annotate tokens in place so ordinary Lua and line numbers survive."""

    def __init__(self, source, line):
        comments = []
        self.tokens = list(lex(source, line, comments))
        # Replace only actual // comment markers, keeping byte offsets stable.
        chars = list(source)
        for pos in comments:
            chars[pos:pos+2] = "--"
        self.source = "".join(chars)
        self.short_line = None
        self.i = 0
        self.temp = "__p8"
        while self.temp in source:
            self.temp += "_"

    @property
    def current(self):
        return self.tokens[self.i]

    def fail(self, message):
        raise ValueError(f"{self.current.line}: {message}, got {self.current.text or 'EOF'!r}")

    def take(self, expected=None):
        token = self.current
        if not token.text or (expected and token.text != expected):
            self.fail("expected " + (expected or "expression"))
        self.i += 1
        return token

    def accept(self, text):
        if self.current.text == text:
            return self.take()

    def name(self):
        if not NAME.fullmatch(self.current.text) or self.current.text in KEYWORDS:
            self.fail("expected name")
        return self.take()

    def render(self):
        self.block()
        if self.current.text:
            self.fail("unexpected block terminator")
        out = []
        last = 0
        for token in self.tokens:
            out.append(self.source[last:token.start])
            out.append(token.prefix + token.text + token.suffix)
            last = token.end
        return "".join(out)

    def expressions(self):
        self.expr()
        while self.accept(","):
            self.expr()

    def expr(self, minimum=1):
        first = self.current
        op = first.text
        if op in ("-", "not", "#") or op in READS:
            self.take()
            self.expr(11)
            if op in READS:
                first.text = READS[op] + "("
                self.tokens[self.i-1].suffix += ")"
        elif self.accept("function"):
            self.function_body()
        elif op == "{":
            self.table()
        elif op == "(" or (NAME.fullmatch(op) and op not in KEYWORDS):
            self.prefix_expr()
        elif op in ("nil", "false", "true", "...") or re.match(r"""[\d.'"\[]""", op):
            self.take()
            if op[:2].lower() in ("0b", "0x"):
                first.text = literal(op)
        else:
            self.fail("expected expression")

        while PRECEDENCE.get(self.current.text, 0) >= minimum:
            operator = self.take()
            power = PRECEDENCE[operator.text]
            self.expr(power if operator.text in ("^", "..") else power+1)
            if operator.text in BITS:
                first.prefix = "__p8bits." + BITS[operator.text] + "(" + first.prefix
                operator.text = ","
                self.tokens[self.i-1].suffix += ")"
            elif operator.text == "\\":
                first.prefix = "flr(" + first.prefix
                operator.text = "/"
                self.tokens[self.i-1].suffix += ")"

    def table(self):
        self.take("{")
        while not self.accept("}"):
            if self.accept("["):
                self.expr()
                self.take("]")
                self.take("=")
            elif self.current.text and self.tokens[self.i+1].text == "=":
                self.name()
                self.take("=")
            self.expr()
            if not (self.accept(",") or self.accept(";")):
                self.take("}")
                break

    def prefix_expr(self):
        # Track the final selector so compound assignments evaluate both the
        # receiver and the key once, including calls such as get()[next_id()].
        if self.accept("("):
            self.expr()
            self.take(")")
            kind = "group"
        else:
            self.name()
            kind = "name"
        selector = None
        while True:
            token = self.current
            if self.accept("."):
                selector = token
                self.name()
                kind = "field"
            elif self.accept("["):
                selector = token
                self.expr()
                self.take("]")
                kind = "index"
            elif token.text in ("(", ":", "{") or token.text.startswith(("'", '"', "[")):
                if self.accept(":"):
                    self.name()
                if self.accept("("):
                    if not self.accept(")"):
                        self.expressions()
                        self.take(")")
                elif self.current.text == "{":
                    self.table()
                elif self.current.text.startswith(("'", '"', "[")):
                    self.take()
                else:
                    self.fail("expected call arguments")
                kind = "call"
            else:
                return kind, selector

    def function_body(self):
        self.take("(")
        if not self.accept(")"):
            while not self.accept("..."):
                self.name()
                if not self.accept(","):
                    break
            self.take(")")
        self.block()
        self.take("end")

    def block(self, line=None):
        while self.current.text not in ("", "end", "else", "elseif", "until"):
            if line is not None and self.current.line != line:
                return
            self.statement()
            self.accept(";")

    def conditional(self):
        start = self.take()
        condition = self.current
        self.expr()
        keyword = "then" if start.text == "if" else "do"
        if not self.accept(keyword):
            last = self.tokens[self.i-1]
            if condition.text != "(" or last.text != ")" or self.current.line != start.line:
                self.fail("expected " + keyword)
            last.suffix += " " + keyword + " "
            previous = self.short_line
            self.short_line = start.line
            self.block(start.line)
            if start.text == "if" and self.current.line == start.line and self.accept("else"):
                self.block(start.line)
            self.short_line = previous
            self.tokens[self.i-1].suffix += " end"
            return
        self.block()
        if start.text == "if":
            while self.accept("elseif"):
                self.expr()
                self.take("then")
                self.block()
            if self.accept("else"):
                self.block()
        self.take("end")

    def statement(self):
        if marker := self.accept("?"):
            if self.current.line != marker.line or not self.current.text:
                self.fail("expected print arguments")
            marker.text = "print("
            self.expressions()
            if self.tokens[self.i-1].line != marker.line:
                raise ValueError(f"{marker.line}: print shorthand must fit on one line")
            self.tokens[self.i-1].suffix += ")"
        elif self.current.text in ("if", "while"):
            self.conditional()
        elif self.accept("for"):
            self.name()
            if not self.accept("="):
                while self.accept(","):
                    self.name()
                self.take("in")
            self.expressions()
            self.take("do")
            self.block()
            self.take("end")
        elif self.accept("repeat"):
            self.block()
            self.take("until")
            self.expr()
        elif self.accept("do"):
            self.block()
            self.take("end")
        elif self.accept("function"):
            self.name()
            while self.accept("."):
                self.name()
            if self.accept(":"):
                self.name()
            self.function_body()
        elif self.accept("local"):
            if self.accept("function"):
                self.name()
                self.function_body()
            else:
                self.name()
                while self.accept(","):
                    self.name()
                if self.accept("="):
                    self.expressions()
        elif self.accept("return"):
            if self.short_line and self.current.line != self.short_line:
                return
            if self.current.text not in ("", ";", "end", "until", "else", "elseif"):
                self.expressions()
        elif self.accept("break") or self.accept(";"):
            return
        else:
            first = self.current
            kind, selector = self.prefix_expr()
            if kind == "call":
                return
            if self.current.text in COMPOUND:
                self.compound(first, kind, selector)
            else:
                while self.accept(","):
                    self.prefix_expr()
                self.take("=")
                self.expressions()

    def compound(self, first, kind, selector):
        operator = self.take()
        op = operator.text[:-1]
        if kind == "name":
            target = first.text
        elif kind in ("index", "field"):
            obj, key = self.temp+"obj", self.temp+"key"
            first.prefix = f"do local {obj},{key}=" + first.prefix
            selector.text = ","
            tail = self.tokens[self.i-2]
            if kind == "field":
                tail.text = '"' + tail.text + '"'
            else:
                tail.text = ""
            target = f"{obj}[{key}]"
        else:
            self.fail("invalid compound assignment")
        self.expr()
        operator.text = ("; "+target if kind != "name" else "") + " = "
        if op in BITS:
            operator.text += f"__p8bits.{BITS[op]}({target}, "
        else:
            operator.text += ("flr(" + target + " / " if op == "\\" else target+" "+op+" ") + "("
        last = self.tokens[self.i-1]
        last.suffix += "))" if op == "\\" else ")"
        if kind != "name":
            last.suffix += " end"


def lua_bounds(cart):
    header = re.search(r"(?m)^__lua__\r?\n", cart)
    if not header:
        raise ValueError("1: missing __lua__ section")
    start = header.end()
    section = re.compile(r"(?m)^__\w+__\r?$").search(cart, start)
    end = section.start() if section else len(cart)
    return start, end


def transpile(cart):
    start, end = lua_bounds(cart)
    lua = Parser(cart[start:end], cart.count("\n", 0, start)+1).render()
    return cart[:start] + lua + cart[end:]


def preprocess(source: Path, processed: Path):
    compiler = Path(__file__).resolve().parents[2] / "compiler"
    sys.path.insert(0, str(compiler))
    from p8 import prepare
    prepare(source, processed)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--debug-source", type=Path, help="unused by the test harness")
    args = cli.parse_args()
    try:
        if args.source.suffix == ".lua":
            source = args.source.read_bytes().decode("latin1")
            result = transpile(source) if "__lua__" in source else source
        else:
            with tempfile.TemporaryDirectory() as tmp:
                processed = Path(tmp) / "processed.p8"
                preprocess(args.source, processed)
                source = processed.read_bytes().decode("latin1")
                result = transpile(source)
    except Exception as error:
        cli.exit(1, f"{args.source}:{error}\n")
    args.output.write_bytes(result.encode("latin1"))
