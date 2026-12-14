// SFxT Ember's identity (the library's common/ProductIdentity.hxx): its own names, folders, named objects and log names,
// so it never shows SF4 or SFV Ember's and never shares a settings folder, a link mailbox or a log with either.
// Constant-initialized, as SF4 and SFV Ember's are, so a crash handler or a static initializer can read it.
//
// SFxT uses red focus over neutral charcoal, including the launcher. Amber is a pending status, not an
// interaction colour. The mark comes from assets/brand/sfxt-ember-mark.rgba.
//
// Its releases are the pre-releases of its own repository, which the library's updater reads (docs/design/SFXT_UPDATER.md).
// No outbound link, no Discord companion and no Steam game (the game is delisted; most play the community build, which
// has no Steam). Its bridge is SFxT's own (EMBER_SERVICE, cmake); friends live on the account service every Ember game
// shares (below).

#include "common/ProductIdentity.hxx"
#include "ember/SfxtRanks.hxx"
#include "EmbeddedBrand.hxx"

#ifndef SF4E_ACCOUNT_SERVICE
#error "SF4E_ACCOUNT_SERVICE comes from cmake/sfxt_70_ember_shell.cmake (the library's EMBER_ACCOUNT_SERVICE)"
#endif

namespace {

// SFxT Ember's own words where the shared catalog names SF4 Ember or the Ultra: its name, and the pick's Ultra, which is
// the partner (SfxtPick.hxx). English only for now; the other languages read the shared words.
#include "SfxtLocale.inc"

constexpr ember::LocaleOverlay kLocaleOverlays[] = {
	{"en", kEnglish},
	{nullptr, nullptr},
};

constexpr unsigned kRed = 0xFF6669;
constexpr ember::ShellTheme kTheme = {
	.ink = 0x141315, .frame = 0x19171A, .panel = 0x211D20,
	.button = 0x342529, .header = 0x402429, .hover = 0x49272D, .border = 0x4C363D,
	.accentLight = 0xFFAAAA, .text = 0xF6EFF0, .muted = 0xC2B4B8,
	.live = 0xFF4357, .danger = 0xFFBBB5, .ready = 0xA4CEA0,
	.frameHover = 0x39292E, .active = 0x4B262C, .pressed = 0x742F39, .scrollHover = 0x80404B,
	.rowAlt = 0x75525A, .plot = 0xFF969B, .pending = 0xF1C477,
	.shade = 0x100F11, .portrait = 0x262125, .pill = 0x393035,
	.entryText = 0xF6EFF0, .entryTextDisabled = 0xA09197,
	.corner = 4.f, .cut = 0.f, .headingSlant = 0.f, .rule = 0x4C363D,
	.barFocus = false, .quietButtons = false, .upperTitles = false, .promptOnGround = false,
};

// SFxT's fighter pictures are the faces of its select screen (SfxtPictures), 128 pixels square: a frame that shows a
// figure never enlarges one past twice its pixels. Shown clean, with no scan lines: the game's portraits are stylized
// already.
constexpr ember::PictureShapes kPictures = {128.f, 128.f, true, ember::ScreenTreatment::Clean};

// SFxT's battle HUD (the cockpit), measured in a room's fight at 1920x1080 (2026-12-04) and read in a 1280x720 frame,
// scaled evenly to fit and centred. The plates are the game's "PLAYER1" and "PLAYER2" labels over the life bars (x
// 121-209 and 1066-1157, y 63-74; the bars start at y 85), which the split layout covers with the room's names, as SF4
// Ember covers USF4's. Across the top the HUD ends with the round marks under the bars (y 149-175), at y 176; in the
// bottom corners it starts with the cross gauges (y 606), and between them (to x 427, from 853) the bottom is clear to
// the foot. SFxT's own screen adjust moves the cockpit (game/Setting.hxx), which Ember does not read: the measure is at
// the default.
constexpr ember::BattleHud kBattleHud = {
	1280.f, 720.f,
	{{117.f, 60.f, 213.f, 77.f}, {1063.f, 60.f, 1161.f, 77.f}},
	false,
	{{117.f, 60.f, 213.f, 77.f}, {1063.f, 60.f, 1161.f, 77.f}},
	176.f,
	604.f,
	false,
};

constexpr ember::ProductIdentity kSfxtEmber = {
	{
		.productName = "SFxT Ember",
		.shortName = "SFxT Ember",
		.gameName = "Street Fighter X Tekken",
		.accent = kRed,
		.mark = sf4e::ui::brand::Pixels,
		.markSize = sf4e::ui::brand::Size,
		// The menu artwork (assets/brand/README.md), beside the sidecar: the shell is a surface of its own, the game's
		// menu never shows through it. Background artwork's Static keeps it; the gallery fades the game's pictures over it.
		.menuBackdrop = L"brand/sfxt-ember-menu-background.png",
		.theme = &kTheme,
		.battleHud = &kBattleHud,
		// A seat shows a fighter only where its player shared a pick: SFxT Ember has no profile main yet.
		.roomFacesArePicks = true,
		// Another fighter's Rematch over the WIN shows once the room has their Ready, as in SF4 Ember.
		.answersFromInput = false,
		// The bands as the game's own Battle Classes, D to Grand Master, with its emblems (SfxtRanks.hxx).
		.rankingClasses = sfxte::ranks::kBattleClasses,
		.rankingClassName = nullptr,
		.rematchOnResults = false,
		.leaveGuardSeconds = 0,
		.mainStartsUnset = true,
		.pictures = &kPictures,
		// The post-match prompt answers only through its buttons' confirm: the pad's MK is B, the prompt's Back to room,
		// and a habitual MK after the KO must not leave the room or the next game (Beta 21 feedback).
		.postMatchConfirmOnly = true,
		// Automatic desync reports get a day's budget of their own beside the crash reports' (Beta 22).
		.problemReportsPerDay = 12,
	},
	// Beside the sidecar (settingsBesideModule): SFxT Ember has no installer, and each copy on one PC (the two-copy
	// test's folders) keeps its own settings and Ember ID.
	L"SFxTEmber",
	true,
	L"SFxTEmber",
	L"Local\\SFxTEmber.Launcher.",
	L"Local\\sfxte-video-",
	L".sfxte-video-tmp",
	"ember-sfxt",
	"sfxt",
	// The site's /x page opens SFxT Ember, as /j opens SF4 Ember and /v SFV Ember (the library's server/ember-short). It must be
	// deployed before a build with this prefix ships.
	"https://embernetplay.link/x#",
	// SFxT Ember's betas are pre-releases v1.0.0-beta.<n> of its public repository, each with sfxt-ember-<version>.zip, whose
	// GitHub digest the updater checks (docs/design/SFXT_UPDATER.md). Its version is a beta, so the update channel it starts
	// on is Beta, which reads this repository and takes pre-releases. No Nightly line: that channel has no repository, and
	// its check offers nothing and makes no request.
	"Ember-Netplay-Org/SFXT-Ember-Netplay",
	"",
	"sfxt-ember-",
	L"sfxt-ember-update-",
	L"sfxte-updater-",
	L"sfxt-ember-update.log",
	L"sfxt-ember-launcher.exe",
	L"Updater.exe",
	L"SfxtSidecar.dll",
	L"SFTK.exe",
	// No Steam game: the library's launcher, which alone reads this, is not SFxT's (SfxtLauncher starts the game).
	{"", L"", L""},
	// No Discord companion.
	L"",
	L"sfxt.log",
	L"sfxt-launcher.log",
	L"sfxt-crash.log",
	L"sfxt-crash-",
	kLocaleOverlays,
	// The room matches' replays (docs/design/EMBER_REPLAYS.md): Import replay takes these.
	"*.sfxtreplay",
	// Friends live on SF4 Ember's production bridge, the account service every Ember game shares, so a player has one
	// friend list in all of them (netplay/AccountRoutes.hxx says which request goes where); rooms, rankings, points and
	// the player's own card stay on SFxT's bridge. The build sets it (cmake/sfxt_70_ember_shell.cmake, from the
	// library's EMBER_ACCOUNT_SERVICE; empty when that names SFxT's own bridge again).
	SF4E_ACCOUNT_SERVICE,
	// No outbound links.
	nullptr,
	// The game's requests go to SFxT's own bridge alone: the helper's trusted services are shared with SF4 Ember, whose
	// bridge refuses an SFxT room, so another selected service is never asked; private rooms' games are reported there
	// (the library's netplay/AccountRoutes.hxx GameServiceFor).
	ember::GameService::Own,
};

} // namespace

namespace ember {
const ProductIdentity& Product() { return kSfxtEmber; }
} // namespace ember
