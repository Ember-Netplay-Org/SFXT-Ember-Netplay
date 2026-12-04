#pragma once

// The launcher's window (docs/design/EMBER_LAUNCHER.md): the pages SFxT Ember's launcher shows before the game, in Ember's
// look, as SF4 and SFV Ember's launch window has it (the library's GameMenu: the words on the left, the choices as cards on
// the right, keys, mouse and pads). The launcher starts the game itself; the window only asks and answers.
//   The folder page: "Where is Street Fighter X Tekken?" with the Game folder card (Select browses), the folder's check in
//   one line, and Continue only for a folder the game can start from. Back: none on the first start, Close when the player
//   asked to change the folder, the problem page when it came from there.
//   The problem page: what stopped a start (sfxt/GameCheck.hxx) with the folder, Try again (or Start offline) where a
//   second try can help, and Choose another folder, which opens the folder page.
//   The save page: the once-only question about the player's existing save (sfxt/FirstStart.hxx).

#include <functional>
#include <memory>
#include <string>
#include <variant>

#include "sfxt/GameCheck.hxx"

namespace sfxte::launcherwindow {

using sfxt::gamecheck::Finding;

// The launcher's own folder check, which the folder page runs on each folder the player picks, so the page and the start
// agree.
using CheckFolder = std::function<Finding(const std::wstring& folder)>;

// What opens the folder and problem pages: NoFolder opens the folder page, any other result the problem page. `folder` is
// the folder it is about, or the one the folder page starts on; `firstStart`: no folder was ever chosen.
struct Question {
	Finding finding;
	std::wstring folder;
	bool firstStart = false;
};

struct Answer {
	enum class Kind { Start, Close, Unavailable } kind = Kind::Close; // Unavailable: no window could be opened
	std::wstring folder;
	bool chosen = false; // picked on the folder page: the launcher remembers it
};

// The save question: when the player's save was last written ("Wednesday, 3 December 2026, 21:40"), and why the last copy
// failed (empty: it was not tried).
struct SaveQuestion {
	std::string savedOn, failure;
};
// Unavailable: no window could be opened (nothing was asked).
enum class SaveAnswer { Copy, StartFresh, Close, Unavailable };

// One window for the pages before a start: opened at the first question, kept for the next, closed before the game starts.
class Window {
public:
	Window();
	~Window();
	Window(const Window&) = delete;
	Window& operator=(const Window&) = delete;

	Answer AskGame(const Question& question, const CheckFolder& check);
	SaveAnswer AskSaveCopy(const SaveQuestion& question);
	void Close();

private:
	bool Open();
	struct Surface;
	std::unique_ptr<Surface> surface_;
};

// The developer's way to a picture of a page (docs/guides/DEV_SWITCHES.md --render-page): the page drawn off screen at
// `width` x `height` (scale 1) and written to `png`. No input is read.
using Page = std::variant<Question, SaveQuestion>;
bool RenderPage(const Page& page, const CheckFolder& check, int width, int height, const std::wstring& png);

} // namespace sfxte::launcherwindow