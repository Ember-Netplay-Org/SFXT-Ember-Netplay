"""The sidecar's text output that the tools read: the lines of sfxt.log (src/sfxt/Log.cxx, netplay::Logf) and the lab's
state dump lines (src/battle/DumpLines.hxx: the lab's dumps and a desync report's bytes). Every line kind a tool reads has one record type and one pattern here.

A log line starts with its tag ("checkpoint:", "rollback: present", ...): every writer of sfxt.log puts it first, and the
scripts anchor their patterns at a line's start (src/sfxt/LogStamp.hxx). A "[...]" stamp before the tag, as other logs
write it, is allowed. read() yields the lines of the kinds asked for; parse() names one line's kind. Standard library only.
"""
import dataclasses
import re
from typing import Optional

STAMP = r"(?:\[[^\]]*\]\s*)?"


@dataclasses.dataclass(frozen=True)
class BattleStart:
    """`battle System <p>: ...` (NetplayBattle) or `e2e: battle <key> start ...` (the e2e harness): a battle begins."""


@dataclasses.dataclass(frozen=True)
class Checkpoint:
    """A confirmed frame's hash: `checkpoint: <frame> <hash>` (NetplayBattle) or the older sidecar's
    `net: final frame <frame> checksum <hash>`. The hash is hex, 0x and leading zeros allowed."""
    frame: int
    value: int


@dataclasses.dataclass(frozen=True)
class Rollback:
    """The present probe's line for one rollback (src/lab/PresentProbe.hxx):
    `rollback: present P: shown S -> loaded L, replayed R to T, ...`. The probe's first version wrote `replayed R`
    without `to T`: replayed_to is None there."""
    present: int
    shown: int
    loaded: int
    replayed_to: Optional[int]
    detail: str  # everything after "present P: "


@dataclasses.dataclass(frozen=True)
class PresentNote:
    """A present probe line `present: ...` that names a present (`... present P ...`; the last one when several)."""
    present: int
    text: str  # everything after "present: "


@dataclasses.dataclass(frozen=True)
class Hitch:
    """`hitch: frame F: work ...` (battle/FrameTimes): a frame that took long."""
    frame: int
    text: str  # everything after "frame F: "


@dataclasses.dataclass(frozen=True)
class CoverageEvent:
    """`coverage: frame F: <key>` (lab/Coverage): a key first met at frame F of the battle."""
    frame: int
    key: str


@dataclasses.dataclass(frozen=True)
class CoverageBattle:
    """`coverage: battle N: <text>` (lab/Coverage): the battle's counts ("key n, key n"), then its match tally lines."""
    battle: int
    text: str

    @property
    def summary(self):
        """Whether this is the battle's line of counts (it closes the battle), not one of its match tally lines."""
        return "match tallies" not in self.text

    @property
    def flows(self):
        """{scene request: count} of the counts' `flow <name> <n>` keys."""
        return {name: int(n) for name, n in re.findall(r"flow (\w+) (\d+)", self.text)}


@dataclasses.dataclass(frozen=True)
class SoundFollow:
    """`sound: real H follows stub S of frame F (cat C a A b B), ...` (BattleSoundAudit): real sound H plays stub S."""
    handle: int
    stub: int
    frame: int
    cat: int
    a: int
    b: int


@dataclasses.dataclass(frozen=True)
class SoundPlay:
    """`sound: play stub[-resim] actor X cat C a A b B cue Q e E -> H frame F`: the game played stub H at frame F."""
    cat: int
    a: int
    b: int
    handle: int
    frame: int


@dataclasses.dataclass(frozen=True)
class SoundStop:
    """`sound: stop stub actor X handle H frame F`: the game stopped stub H at frame F."""
    handle: int
    frame: int


@dataclasses.dataclass(frozen=True)
class SoundTally:
    """`sound: <what>: N stub plays ... N real starts ... N taken back by a rollback`: a battle's sound counts."""


@dataclasses.dataclass(frozen=True)
class NetplayBattleOver:
    """`netplay: battle over: ...` (NetplayBattle): a netplay battle ends."""


@dataclasses.dataclass(frozen=True)
class GameResult:
    """`game: result final at frame F (...): winner side W, rounds A-B` (GameBattle)."""
    frame: int
    winner_side: int
    rounds: tuple


@dataclasses.dataclass(frozen=True)
class MatchForced:
    """`match: forcing picks <picks>, stage <stage>[, all human]`: the sidecar's forced match."""
    picks: str
    stage: str


@dataclasses.dataclass(frozen=True)
class DeveloperLaunch:
    """`match: developer launch <picks> on <stage>/<floor>[ (all floors|fixed)], ...` (sfxt/DevLaunch)."""
    picks: str
    stage: str  # as written, with its floor
    all_floors: bool


@dataclasses.dataclass(frozen=True)
class RequestFilled:
    """`match: request filled without the select screens` or `... from the launch`: a battle took the forced request."""


# Each line kind's pattern (after the stamp) and how its match becomes the record.
_KINDS = {
    BattleStart: [(r"(?:battle System\b|e2e: battle \S+ start\b)", lambda m: BattleStart())],
    Checkpoint: [(r"checkpoint:\s+(\d+)\s+(?:0x)?([0-9a-fA-F]+)(?=\s|$)", lambda m: Checkpoint(int(m[1]), int(m[2], 16))),
                 (r"net: final frame\s+(\d+)\s+checksum\s+(?:0x)?([0-9a-fA-F]+)(?=\s|$)",
                  lambda m: Checkpoint(int(m[1]), int(m[2], 16)))],
    Rollback: [(r"rollback: present (\d+): (shown (-?\d+) -> loaded (-?\d+)(?:, replayed \d+(?: to (-?\d+))?)?.*)",
                lambda m: Rollback(int(m[1]), int(m[3]), int(m[4]), None if m[5] is None else int(m[5]), m[2].strip()))],
    PresentNote: [(r"present: (.*present (\d+).*)", lambda m: PresentNote(int(m[2]), m[1].strip()))],
    Hitch: [(r"hitch: frame (\d+): (.*)", lambda m: Hitch(int(m[1]), m[2].strip()))],
    CoverageEvent: [(r"coverage: frame (-?\d+): (.+)$", lambda m: CoverageEvent(int(m[1]), m[2]))],
    CoverageBattle: [(r"coverage: battle (\d+): (.*)$", lambda m: CoverageBattle(int(m[1]), m[2]))],
    SoundFollow: [(r"sound: real ([0-9a-f]{8}) follows stub ([0-9a-f]{8}) of frame (-?\d+) \(cat (\d+) a (-?\d+) b (-?\d+)\)",
                   lambda m: SoundFollow(int(m[1], 16), int(m[2], 16), int(m[3]), int(m[4]), int(m[5]), int(m[6])))],
    SoundPlay: [(r"sound: play stub(?:-resim)? actor \S+ cat (\d+) a (-?\d+) b (-?\d+) cue -?\d+ e -?\d+ -> ([0-9a-f]{8}) "
                 r"frame (-?\d+)", lambda m: SoundPlay(int(m[1]), int(m[2]), int(m[3]), int(m[4], 16), int(m[5])))],
    SoundStop: [(r"sound: stop stub actor \S+ handle ([0-9a-f]{8}) frame (-?\d+)",
                 lambda m: SoundStop(int(m[1], 16), int(m[2])))],
    SoundTally: [(r"sound: .*?: \d+ stub plays .*?\d+ real starts .*?\d+ taken back by a rollback", lambda m: SoundTally())],
    NetplayBattleOver: [(r"netplay: battle over:", lambda m: NetplayBattleOver())],
    GameResult: [(r"game: result final at frame (\d+) .*winner side (\d), rounds (\d+)-(\d+)",
                  lambda m: GameResult(int(m[1]), int(m[2]), (int(m[3]), int(m[4]))))],
    MatchForced: [(r"match: forcing picks (\S+), stage (\S+?)(?:, all human)?$", lambda m: MatchForced(m[1], m[2]))],
    DeveloperLaunch: [(r"match: developer launch (\S+) on (\S+?)(?: \((all floors|fixed)\))?,",
                       lambda m: DeveloperLaunch(m[1], m[2], m[3] == "all floors"))],
    RequestFilled: [(r"match: request filled (?:without the select screens|from the launch)", lambda m: RequestFilled())],
}
_PATTERNS = {kind: [(re.compile("^" + STAMP + pattern), build) for pattern, build in forms] for kind, forms in _KINDS.items()}


@dataclasses.dataclass(frozen=True)
class Line:
    """One log line of a known kind: its number in the file (from 1), its text without the line break, its record."""
    number: int
    text: str
    record: object


def parse(text, kinds=tuple(_KINDS)):
    """The record of one log line (without its line break) if it is one of `kinds`, else None."""
    for kind in kinds:
        for pattern, build in _PATTERNS[kind]:
            m = pattern.match(text)
            if m:
                return build(m)
    return None


def read(path, *kinds):
    """Yields a Line for every line of the log at `path` that is one of `kinds` (every kind above when none is given)."""
    kinds = kinds or tuple(_KINDS)
    with open(path, encoding="utf-8", errors="replace") as f:
        for number, raw in enumerate(f, 1):
            text = raw.rstrip("\r\n")
            record = parse(text, kinds)
            if record is not None:
                yield Line(number, text, record)


# ---- state dumps ----

@dataclasses.dataclass(frozen=True)
class DumpLine:
    """One line of a state dump (battle/DumpLines.hxx): `<part> #<ordinal> +0x<offset> <hex bytes>`; part names may hold
    spaces."""
    part: str
    ordinal: int
    offset: int
    data: bytes


_DUMP_LINE = re.compile(r"^(.+?) #(\d+) \+0x([0-9A-Fa-f]+) ([0-9a-f]*)$")


def dump_line(text):
    """The DumpLine of one line of text, or None when it does not have the dump's line form."""
    m = _DUMP_LINE.match(text.rstrip("\r\n"))
    return DumpLine(m[1], int(m[2]), int(m[3], 16), bytes.fromhex(m[4])) if m else None


def read_dump(path):
    """Yields the DumpLine of every line of the state dump at `path` that has the dump's line form."""
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = dump_line(raw)
            if line:
                yield line
