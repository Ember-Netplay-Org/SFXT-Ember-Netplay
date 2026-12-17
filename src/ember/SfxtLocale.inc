// SFxT Ember's English words over the shared catalog (SfxtProduct.cxx's locale overlay): its name where the shared words
// name SF4 Ember, Partner where they name the Ultra (the pick's Ultra is the partner, SfxtPick.hxx), Gems where they name
// a fighter's options (the table options' row, SfxtSelectionScreen's FillGems), and AP (account
// points) for Ember's account points, which the shared words call BP: in SFxT, BP is the game's own Battle Points, the
// currency of its Battle Class, and Ember's points are not that. PO text, read by the library's Localization as a layer
// over locales/en.po; an English word here stands in every language that has none of its own (LayerProductOverlays).
// The updater's words (the launcher's Updates window, Updater.exe's notices, the game's update messages) name SFxT Ember,
// its game, its files and its update log where the shared words name SF4's (docs/design/SFXT_UPDATER.md).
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

msgid "room.training.detail"
msgstr "Practise without leaving the room. Press Start in Training for Button Configuration. F10 returns to the room."

msgid "room.training.unavailable"
msgstr "To practise or change buttons, leave your seat or wait at an empty table before you ready up."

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

msgid "room.fighter_options"
msgstr "Gems"

msgid "selection.additional_options.detail"
msgstr "Choose each fighter's gem set, or build your own."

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

msgid "identity.state.disabled_detail"
msgstr "Your player name and team are your profile. Create an Ember ID on this PC to use public rooms, or restore your existing ID from a backup."

msgid "public.setup_detail"
msgstr "Create a local Ember ID if needed and trust SFxT Ember's room service (sfxt-bridge.embernetplay.link). If you already have a backup, restore it under Ember ID first."

msgid "public.setup_body"
msgstr "Set up your Ember ID to see rooms. Join with Steam running and signed in, or with Discord linked."

msgid "public.other_builds"
msgstr "Rooms are open, but none match your setup. Check the host's Ember version, Community Fix v1.2 files and voice language."

msgid "public.failure.steam_required"
msgstr "Open Steam, make sure you’re signed in, then try again. You don’t need to own SFxT on Steam."

msgid "public.failure.account_required"
msgstr "Open Steam and make sure you’re signed in, or connect Discord in Settings > Online > Discord. You don’t need to own SFxT on Steam."

msgid "launcher.update_failed"
msgstr "The update could not be installed. Close the game and the launcher before retrying. See %TEMP%\\sfxt-ember-update.log; the replaced files are kept in .ember-update-backups."

msgid "recovery.d3d_failed"
msgstr "The updates window could not start Direct3D 9. To update by hand, extract the new zip over your SFxT Ember folder."

msgid "updates.install_detail"
msgstr "Close Street Fighter X Tekken before installing. The package is verified before installation. Your settings, saves and replays are kept."

msgid "updates.close_detail"
msgstr "Close the updater without starting Street Fighter X Tekken. Any running operation is cancelled."

msgid "updates.start_game"
msgstr "Start Street Fighter X Tekken"

msgid "updates.start_game_detail"
msgstr "Close the updater and start Street Fighter X Tekken with SFxT Ember."

msgid "services.update_prepared"
msgstr "Update prepared. Restarting SFxT Ember..."

msgid "update.no_zip_asset"
msgstr "Latest release has no SFxT Ember ZIP asset."

msgid "update.close_sf4"
msgstr "Close Street Fighter X Tekken before installing an update."

msgid "update.download_failed"
msgstr "Download failed ({0}). Manual download: {1} (details in %TEMP%\\sfxt-ember-update.log)"

msgid "update.missing_binaries"
msgstr "Downloaded package is missing sfxt-ember-launcher.exe or SfxtSidecar.dll."

msgid "update.notice.waiting_launcher"
msgstr "Waiting for SFxT Ember to close..."

msgid "update.notice.reopens"
msgstr "SFxT Ember opens again when it is done."
)po";
