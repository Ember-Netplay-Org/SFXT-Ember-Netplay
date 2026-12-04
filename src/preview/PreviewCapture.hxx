#pragma once

// A costume's sources taken from the frames the game draws (docs/design/EMBER_COSTUMES.md, "The pass"): the back buffer
// read through the device (resolved first when it is multisampled), the Customize editor's model side cropped and
// shrunk to the stored size; in LookStyle::CutOut also the figure cut out of a frame drawn over two backdrops
// (TwoBackdrops.hxx, CutOut.hxx). The framing rule (LookFit.hxx) makes the picture from them. Called with each presented
// frame before Ember draws on it. Game thread.

#include "preview/PreviewImage.hxx"
#include "preview/TwoBackdrops.hxx"

#include <optional>
#include <string>

struct IDirect3DDevice9;
struct IDirect3DSurface9;

namespace sfxt::preview {

// How the costume pictures are made: the figure as the editor shows it, before its brick wall, or cut out of it.
enum class LookStyle { Wall, CutOut };

// A look's sources as the capture gives them and the cache keeps them, at the stored height (LookFit.hxx).
struct LookSources {
	Bgra walled;                // the frame as the game drew it, kSourceBox: the figure before the wall (opaque)
	std::optional<Bgra> cutOut; // the figure alone, kCutOutBox, premultiplied (CutOut.hxx), when it was made
	std::string noCutOut;       // why there is none, in LookStyle::CutOut
};

// A look's sources, over the frames they take: the walled source from the frame the pass asks for and, in
// LookStyle::CutOut, the cut-out of the frame after the next (TwoBackdrops learns the scene target in between).
class LookGrab {
public:
	enum class Progress { Waiting, Done, Failed };
	explicit LookGrab(LookStyle style) : style_(style) {}
	LookGrab(const LookGrab&) = delete;
	LookGrab& operator=(const LookGrab&) = delete;
	// A grab left before it is done lets the armed frames go (TwoBackdrops::Cancel).
	~LookGrab();
	// Each presented frame from the one asked for on: Waiting while the cut-out's frame is still to come; Done with the
	// sources (a cut-out that could not be made leaves the walled source alone, LookSources::noCutOut says why); Failed
	// when not even the walled source could be read (Failure says why).
	Progress Frame(IDirect3DDevice9* device);
	LookSources& Sources() { return sources_; }
	const std::string& Failure() const { return failure_; }
	// What the cut-out's frame held (LookStyle::CutOut, once Done with a cut-out).
	const twobackdrops::Counts& Drawn() const { return drawn_; }

private:
	LookStyle style_;
	bool started_ = false;
	bool armed_ = false; // TwoBackdrops holds a grab for this one
	LookSources sources_;
	std::string failure_;
	twobackdrops::Counts drawn_;
};

// A render target's pixels (resolved first when it is multisampled), or none with the reason in *why. Only the two
// 32-bit formats a D3D9 game's targets have in practice.
std::optional<Bgra> ReadSurface(IDirect3DDevice9* device, IDirect3DSurface9* surface, std::string* why);
// The whole frame as it is drawn now (the developer's grab), or none with the reason in *why.
std::optional<Bgra> ReadFrame(IDirect3DDevice9* device, std::string* why);

} // namespace sfxt::preview
