"""The coverage audit's MISSING ranges after a review, each with its verdict and the reason (EMBER_STATE_COVERAGE.md
section 2, F3-F7, and the in-game lab). coverage_table.classify() gives a reviewed range its verdict here instead of
MISSING; a range written by the update and read by gameplay that no row names stays MISSING, so a new gap still fails
check_coverage.py. Python stdlib only.

Each row: (owner pattern (fnmatch, as declared.owns), begin, end, verdict, reason). Offsets are the owner's.
"""
import fnmatch

NOT_IN_NETPLAY = "not in a netplay battle (CPU player, Training mode, the native online session)"
NO_EFFECT_R2 = "reviewed: no effect under rollback (R2 synctest)"
NO_STATE_STATIC = "reviewed: no rollback state (static proof from the decompile corpus)"
CONTEXT_MIXING = "outside the class (context mixing)"  # coverage_table.Verdict.OUTSIDE

_R2 = ("written and read inside the update and in no memento the audit found; the in-game synctest compares every hashed "
       "byte after each replay and met no difference from it over about 1.1 million frames (depths 1-8, random, "
       "mispredict, 12-04): if a set ever fails here, this row is the first suspect")
_P = "XG::SFTK::Battle::"

ROWS = (
    # F3: the input director past its rings and E1.
    (_P + "Input::Detail::Director", 0x200D4, 0x2010C, NOT_IN_NETPLAY,
     "an 8-entry float ring S 0x829150 fills every 60 frames from the online session object (slot 8) and S 0x827630 "
     "turns into the native input delay: offline, as every Ember battle is, nothing is pushed and the sum stays 0"),
    (_P + "Input::Detail::Director", 0x2010C, 0x20114, NOT_IN_NETPLAY,
     "the native rollback's record flag (+0x2010C) and request (+0x20110): mode-2 words, never set offline"),
    (_P + "Input::Detail::Director", 0x2011C, 0x20124, NOT_IN_NETPLAY,
     "the native session's delay bookkeeping beside the ring (S 0x827F30, 0x829A10), idle offline"),
    # F7: never in a netplay battle.
    (_P + "AI::Detail::Actor", 0x0, 0x200, NOT_IN_NETPLAY, "the CPU player: a netplay battle has two human sides"),
    (_P + "Training::Director", 0x0, 0x200, NOT_IN_NETPLAY, "Training mode's director: no netplay battle has one"),
    (_P + "Flow::Common::*Factory", 0x0, 0x20, "flow scene (FlowState: loads target Fight frames, exit/enter, R34)",
     "the flow's scene factories (a name std::string at +0x14): scene machinery, which FlowState handles"),
    # F4: fighter components and holders.
    (_P + "Chara::Detail::CommandComponent", 0x2C, 0x4C, NO_EFFECT_R2,
     "the command interpreter's state; its memento is reached through the fighter's record and the component table "
     "(audit limit 1). " + _R2),
    (_P + "Chara::Detail::CommandComponent", 0x64, 0x68, NO_EFFECT_R2, _R2),
    (_P + "Chara::Detail::StatusComponent", 0x18, 0x20, NO_STATE_STATIC,
     "a weak_ptr (S 0x4D7B40 reads {+0x18, +0x1C}: pointer and control block) made again at the start of every update "
     "of the component: its update (vf3, S 0x8A83D0) first calls S 0x8A7220, its one writer, which clears both words and "
     "finds the component of type 0x11CC2C0 through the battle's System again; that component lives for the battle, "
     "so every frame holds the same pair and a restore has nothing to put back (corpus, 2026-12-04)"),
    (_P + "Chara::Detail::TriggerHolder", 0x18, 0x2C, NO_EFFECT_R2, _R2),
    (_P + "Action::BodyHolder", 0x18, 0x1C, NO_EFFECT_R2, _R2),
    (_P + "Action::AttackHolder", 0xA0, 0xA4, NO_EFFECT_R2, _R2),
    (_P + "Chara::Detail::SightControlComponent", 0xB0, 0xD8, "presentation",
     "the head's look-at (its slot 3 alone writes and reads it): no gameplay reader"),
    # F5: items.
    (_P + "ItemActor_*::Factory", 0x8, 0x18, NO_EFFECT_R2, "the item factories' spawn bookkeeping. " + _R2),
    (_P + "ItemCoordinator::Factory", 0xC, 0x50, NO_EFFECT_R2, "the item coordinator's spawn bookkeeping. " + _R2),
    (_P + "ItemActor_BLR_*", 0x198, 0x1A4, NO_EFFECT_R2, "Vega's claw and mask past the item memento (+0x60..+0x190). " + _R2),
    # F6: coordinators, managers, the projectile, the System.
    (_P + "*::Detail::Coordinator", 0x58, 0x64, NO_EFFECT_R2, "the coordinators' actor bookkeeping (S 0x477D40, 0x4980A0). " + _R2),
    (_P + "Chara::Detail::Coordinator", 0xB8, 0xBC, NO_EFFECT_R2, _R2),
    (_P + "*::Detail::Coordinator", 0xF0, 0x100, NO_EFFECT_R2, "suspend bookkeeping (S 0x886D30, SuspendState). " + _R2),
    (_P + "*::Detail::Coordinator", 0x130, 0x13C, NO_EFFECT_R2, _R2),
    (_P + "Projectile::Detail::Manager", 0xF0, 0x100, NO_EFFECT_R2, "suspend bookkeeping (S 0x886D30, SuspendState). " + _R2),
    (_P + "Projectile::Detail::Manager", 0x130, 0x13C, NO_EFFECT_R2, _R2),
    (_P + "Team::Detail::Actor", 0xF0, 0x100, NO_EFFECT_R2, "suspend bookkeeping (S 0x886D30, SuspendState). " + _R2),
    (_P + "Team::Detail::Actor", 0x130, 0x13C, NO_EFFECT_R2, _R2),
    (_P + "Projectile::Detail::Actor", 0x114, 0x118, NO_EFFECT_R2,
     "the state pointer's control block (S 0x498860: a shared_ptr's second word). " + _R2),
    (_P + "Detail::System", 0x0, 0x4, NO_STATE_STATIC,
     "the System's vftable word: its one writer is ~System (S 0x8309F0), called only from the deleting destructor "
     "(slot 20, S 0x4E6990) when the battle ends; inside a battle it is the vftable (corpus, 2026-12-04)"),
    # The audit's context-mixing rows (its own flag): a shared function's writes attributed to every type it serves.
    ("XG::SFTK::Action::AttributeType", 0x4, 0x1C, CONTEXT_MIXING,
     "Prop::Enumeration::vf0 writes and reads its own enumeration object; the audit typed it as these classes"),
    (_P + "Action::ActorType", 0x4, 0x1C, CONTEXT_MIXING,
     "Prop::Enumeration::vf0 writes and reads its own enumeration object; the audit typed it as these classes"),
    ("XG::SFTK::Action::Engine::Impl", 0x0, 0x4, CONTEXT_MIXING,
     "IMementoable vf5 (a memento entry of another class) attributed to the action engine's first word"),
)


# Words the game's own mementos copy where the audit's record walk does not reach them (its limit 1: a copy made by a
# callee from the arguments it is handed): (owner pattern, begin, end, how). coverage_table counts them as recorded and
# restored. Action::Component's memento (vf3_o28 S 0x88C040; put back by vf4_o28 S 0x88C7E0) holds the AttackHolder
# (Action::Component +0x74, the fighter's ActionComponent +0x90) and the HitHolder (Action::Component +0x280) of every
# fighter's and projectile's action component (Chara::Detail::ActionComponent vf3_o28 S 0x8E9B80, Projectile's S 0xB16850).
SAVED_STATIC = (
    (_P + "Action::AttackHolder", 0x14, 0x9C,
     "the holder's copy-assignment S 0x496330 copies +0x14 (the per-attack limit-reached mask slot 4 reads) first, then "
     "+0x18..+0x9C (0x84 bytes, the counters slot 2 sets it from)"),
    (_P + "Action::AttackHolder", 0xFC, 0x20C,
     "S 0x496330 then copies +0xFC..+0x10C and +0x10C..+0x20C (0x100 bytes)"),
    (_P + "Action::HitHolder", 0x14, 0x98,
     "vf3_o28 copies the HitHolder's +0x14 (memento +0x2A0) and +0x18..+0x98 (0x80 bytes, memento +0x2A4) directly"),
)


def saved_static(owner, word):
    """The SAVED_STATIC row that holds this owner's word, or None."""
    for pattern, begin, end, how in SAVED_STATIC:
        if begin <= word < end and fnmatch.fnmatchcase(owner, pattern):
            return how
    return None


def verdict(owner, word):
    """(verdict, reason) of the reviewed row that holds this owner's word, or None."""
    for pattern, begin, end, v, reason in ROWS:
        if begin <= word < end and fnmatch.fnmatchcase(owner, pattern):
            return v, reason
    return None
