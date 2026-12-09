// SFxT Ember's English words over the shared catalog (SfxtProduct.cxx's locale overlay): its name where the shared words
// name SF4 Ember, Partner where they name the Ultra (the pick's Ultra is the partner, SfxtPick.hxx), and AP (account
// points) for Ember's account points, which the shared words call BP: in SFxT, BP is the game's own Battle Points, the
// currency of its Battle Class, and Ember's points are not that. PO text, read by the library's Localization as a layer
// over locales/en.po; an English word here stands in every language that has none of its own (LayerProductOverlays).
constexpr char kEnglish[] = R"po(msgid ""
msgstr ""
"Content-Type: text/plain; charset=UTF-8\n"
"Language: en\n"

msgid "app.name"
msgstr "SFxT Ember"

msgid "shell.home_title"
msgstr "SFxT EMBER"

msgid "screen.game"
msgstr "SFxT"

msgid "about.version_line"
msgstr "SFxT Ember {0} · {1}"

msgid "brand.subtitle"
msgstr "SFxT  /  ROOMS & ROLLBACK NETPLAY"

msgid "about.ember_detail"
msgstr "Unofficial Street Fighter X Tekken mod, built on Ember (based on sf4e by Anthony Danducci). Iroh / QUIC, GGPO, Dear ImGui and Inter typography. Build: {0}"

msgid "runtime.open_shortcut"
msgstr "SFxT Ember  /  F10 or Start"

msgid "runtime.build_mismatch"
msgstr "Your games do not match. Both players need the same SFxT Ember version, the Community Fix v1.2 game files (not the Steam version alone) and the same voice language."

msgid "runtime.room_join_failed"
msgstr "Could not join the room. Check the invitation, and that both players use the same SFxT Ember version and the Community Fix v1.2 game files."

msgid "runtime.invite_other_build"
msgstr "The host's game does not match yours. Both players need the same SFxT Ember version, the Community Fix v1.2 game files (not the Steam version alone) and the same voice language."

msgid "home.offline_detail"
msgstr "Versus, Arcade and the game's other offline modes."

msgid "selection.ultra_combo"
msgstr "Partner"

msgid "selection.ultra_combo_title"
msgstr "PARTNER"

msgid "selection.ultra_row.detail"
msgstr "Left and Right change your partner here. Select lists every fighter."

msgid "room.ultra.detail"
msgstr "Choose your partner for the next game here, without opening Table options."

msgid "room.ultra.single"
msgstr "This fighter has no other partner to choose."

msgid "postmatch.ultra.detail"
msgstr "Left and Right change your partner for the next game. With a new partner, the next game loads first."

msgid "postmatch.ultra.set"
msgstr "Your partner for the next game is set."

msgid "room.opponent_changed_fighter"
msgstr "Opponent changed to {0}. Check your team before you ready up."

msgid "room.change_fighter.detail"
msgstr "Choose your point fighter and your partner. Return here and select Ready up."

msgid "runtime.ready.selection_unavailable"
msgstr "This team is unavailable. Choose two different fighters, each with an available costume and color."

msgid "runtime.selection_combination_unavailable"
msgstr "This team is unavailable under the room's rules. Choose two different fighters."

msgid "selection.winner_keeps_fighter"
msgstr "You won the last set, so you keep this point fighter. You can still change your partner, costumes and colors."

msgid "rules.winner_keeps_fighter.detail"
msgstr "As at a real arcade, a set's winner stays with the point fighter they won with. Only the partner, costumes and colors can change."

msgid "menu.hint.save_ultra"
msgstr "Save partner"

msgid "points.account_label"
msgstr "AP"
)po";
