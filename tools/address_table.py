"""Reads an X-macro address table: src/game/BattleAddresses.inc and every table written in its row form (PortAddresses.inc,
src/sfxt/GuestSites.inc). Each line is a
row, a // comment or blank. A row is KIND(group, field, ...), its arguments after group and field set by its kind in
KINDS: one number per build (BUILDS order), then the kind's named arguments, a quoted text or a number. A line that is
none of these, or a row whose arguments do not fit its kind, is an error: the C++ side (the X macros) would not build
either. Standard library only.

    table = address_table.read("src/game/BattleAddresses.inc")
    for row in table.of("RING"):
        vftable = table.get("VTABLE", row.group, row.field).value("steam")
        key = row.args["key"]
"""
import dataclasses
import re

BUILDS = ("steam", "community")
PER_BUILD = "per build"  # in KINDS: one number per build, in BUILDS order

# The arguments of each row kind after (group, field): PER_BUILD, or (name, str) for a quoted text, (name, int) for a
# number. A new kind of row, in this file or in another table, is one entry here.
KINDS = {
    "CODE": (PER_BUILD, ("signature", str)),
    "VTABLE": (PER_BUILD, ("rtti", str)),
    "DATA": (PER_BUILD,),
    "OFFSET": (PER_BUILD,),
    "RING": (("key", int),),
    "SEED": (PER_BUILD, ("offset", int)),
    "SITE": (PER_BUILD, ("guest", str), ("orig", str), ("patched", str)),
    "TEXT": (PER_BUILD, ("text", str)),
}

_ROW = re.compile(r"^(\w+)\((.*)\)$")


class TableError(Exception):
    pass


@dataclasses.dataclass(frozen=True)
class Row:
    """One row: its kind, group and field, one number per build (empty for a kind without them, such as RING), the
    kind's named arguments, and the row's line in its file (from 1)."""
    kind: str
    group: str
    field: str
    values: tuple
    args: dict
    line: int

    @property
    def label(self):
        return f"{self.group}.{self.field}"

    def value(self, build):
        """The row's number for a build of BUILDS (0: absent in that build)."""
        return self.values[BUILDS.index(build)]


@dataclasses.dataclass(frozen=True)
class Table:
    """The rows of one table file, in the file's order."""
    path: str
    rows: tuple

    def of(self, kind):
        """The rows of one kind, in the file's order."""
        return [row for row in self.rows if row.kind == kind]

    def get(self, kind, group, field):
        """The row of a kind named group.field (a RING or SEED row names its class by the VTABLE row's group.field)."""
        row = next((row for row in self.rows if (row.kind, row.group, row.field) == (kind, group, field)), None)
        if row is None:
            raise TableError(f"{self.path}: no {kind} row {group}.{field}")
        return row


def _number(token):
    if token.startswith('"'):
        raise ValueError(f"{token} is not a number")
    return int(token, 0)


def _text(token):
    if not (len(token) >= 2 and token.startswith('"') and token.endswith('"')):
        raise ValueError(f"{token} is not a quoted text")
    return token[1:-1]


def _arguments(body):
    """The comma-separated arguments of a row, stripped; a quoted text is one argument, commas and all."""
    tokens, token, quoted = [], "", False
    for c in body:
        if c == '"':
            quoted = not quoted
        if c == "," and not quoted:
            tokens.append(token.strip())
            token = ""
        else:
            token += c
    if quoted:
        raise ValueError("a quoted text is not closed")
    return tokens + [token.strip()]


def parse_row(text, number):
    """The Row of one line, or None for a comment or a blank line. Raises ValueError for anything else."""
    stripped = text.strip()
    if not stripped or stripped.startswith("//"):
        return None
    m = _ROW.match(stripped)
    if not m or m[1] not in KINDS:
        raise ValueError("not a row of a known kind (%s)" % ", ".join(KINDS))
    kind = m[1]
    tokens = _arguments(m[2])
    shape = KINDS[kind]
    wanted = 2 + sum(len(BUILDS) if part == PER_BUILD else 1 for part in shape)
    if len(tokens) != wanted:
        raise ValueError(f"{kind} takes {wanted} arguments, the row has {len(tokens)}")
    group, field, rest = tokens[0], tokens[1], tokens[2:]
    if not (group.isidentifier() and field.isidentifier()):
        raise ValueError(f"group and field must be names, not {group!r} and {field!r}")
    values, args = (), {}
    for part in shape:
        if part == PER_BUILD:
            values, rest = tuple(_number(t) for t in rest[:len(BUILDS)]), rest[len(BUILDS):]
        else:
            name, kind_of = part
            args[name] = (_text if kind_of is str else _number)(rest[0])
            rest = rest[1:]
    return Row(kind, group, field, values, args, number)


def read(path):
    """The Table of one table file. Raises TableError naming the file and line of the first line that is not a row,
    comment or blank."""
    rows = []
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            try:
                row = parse_row(line, number)
            except ValueError as e:
                raise TableError(f"{path} line {number}: {e}: {line.strip()[:120]}") from None
            if row is not None:
                rows.append(row)
    return Table(str(path), tuple(rows))
