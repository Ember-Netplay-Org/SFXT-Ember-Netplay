// DisplayPolicy (src/game/DisplayPolicy.hxx): the present parameters Ember gives the game's device at creation and at
// every Reset. Pure: no device is made.

#include "game/DisplayPolicy.hxx"

#include <doctest/doctest.h>

#include <initializer_list>

using namespace sfxt::game;

namespace {

// The game's request as its display code builds it: a size, full screen or a window, that mode's refresh rate, and the
// game's own vertical sync; the other fields are the game's and must not change.
D3DPRESENT_PARAMETERS Request(UINT width, UINT height, BOOL windowed, UINT refresh)
{
	D3DPRESENT_PARAMETERS params{};
	params.BackBufferWidth = width;
	params.BackBufferHeight = height;
	params.BackBufferCount = 1;
	params.MultiSampleType = D3DMULTISAMPLE_4_SAMPLES;
	params.SwapEffect = D3DSWAPEFFECT_DISCARD;
	params.Windowed = windowed;
	params.FullScreen_RefreshRateInHz = refresh;
	params.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
	return params;
}

// The fields a policy must leave as the game asked (the game's coordinates, HUD and inputs follow its buffer).
void CheckGameFields(const D3DPRESENT_PARAMETERS& params, UINT width, UINT height)
{
	CHECK(params.BackBufferWidth == width);
	CHECK(params.BackBufferHeight == height);
	CHECK(params.BackBufferCount == 1);
	CHECK(params.MultiSampleType == D3DMULTISAMPLE_4_SAMPLES);
	CHECK(params.SwapEffect == D3DSWAPEFFECT_DISCARD);
}

} // namespace

TEST_CASE("Borderless off keeps the game's full screen (and turns vertical sync off)")
{
	D3DPRESENT_PARAMETERS params = Request(1920, 1080, FALSE, 60);
	const bool becameWindow = DisplayPolicy(false).Apply(params);
	CHECK(!becameWindow); // no window to lay out
	CHECK(!params.Windowed);
	CHECK(params.FullScreen_RefreshRateInHz == 60);
	CHECK(params.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE);
	CheckGameFields(params, 1920, 1080);
}

TEST_CASE("Borderless off keeps the game's own window")
{
	D3DPRESENT_PARAMETERS params = Request(1280, 720, TRUE, 0);
	CHECK(!DisplayPolicy(false).Apply(params));
	CHECK(params.Windowed);
	CHECK(params.FullScreen_RefreshRateInHz == 0);
	CHECK(params.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE);
	CheckGameFields(params, 1280, 720);
}

TEST_CASE("Borderless makes a full-screen request a window of the game's size, with no refresh rate")
{
	const DisplayPolicy policy(true);
	D3DPRESENT_PARAMETERS params = Request(1920, 1080, FALSE, 60);
	CHECK(policy.Apply(params)); // the window is laid out over its monitor once the reset has succeeded
	CHECK(params.Windowed);
	CHECK(params.FullScreen_RefreshRateInHz == 0);
	CHECK(params.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE);
	CheckGameFields(params, 1920, 1080);
}

TEST_CASE("Borderless leaves the game's own window where it is")
{
	D3DPRESENT_PARAMETERS params = Request(1280, 720, TRUE, 0);
	params.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE; // nothing to turn off
	CHECK(!DisplayPolicy(true).Apply(params)); // the game's window is not Ember's to move
	CHECK(params.Windowed);
	CHECK(params.FullScreen_RefreshRateInHz == 0);
	CHECK(params.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE);
	CheckGameFields(params, 1280, 720);
}

TEST_CASE("Vertical sync goes at every device, whatever the game asked")
{
	for (const DWORD interval : {static_cast<DWORD>(D3DPRESENT_INTERVAL_ONE), static_cast<DWORD>(D3DPRESENT_INTERVAL_TWO),
			static_cast<DWORD>(D3DPRESENT_INTERVAL_THREE), static_cast<DWORD>(D3DPRESENT_INTERVAL_FOUR)}) {
		D3DPRESENT_PARAMETERS params = Request(1920, 1080, FALSE, 60);
		params.PresentationInterval = interval;
		DisplayPolicy(false).Apply(params);
		CHECK(params.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE);
	}
}
