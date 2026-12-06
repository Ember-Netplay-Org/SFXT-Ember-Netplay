// The dev room's loopback guard (src/ember/DevLoopback.hxx): the public-room and trust steps act only against a service
// on this PC.
#include <doctest/doctest.h>

#include "ember/DevLoopback.hxx"

using sfxte::IsLoopbackOrigin;

TEST_CASE("a service on this PC is loopback")
{
	CHECK(IsLoopbackOrigin("http://127.0.0.1"));
	CHECK(IsLoopbackOrigin("http://127.0.0.1:47924"));
	CHECK(IsLoopbackOrigin("http://localhost:8080"));
	CHECK(IsLoopbackOrigin("http://[::1]:47924"));
	CHECK(IsLoopbackOrigin("https://localhost"));
}

TEST_CASE("any other service is refused")
{
	CHECK_FALSE(IsLoopbackOrigin(""));
	CHECK_FALSE(IsLoopbackOrigin("https://bridge.embernetplay.link"));
	CHECK_FALSE(IsLoopbackOrigin("https://sfxt-bridge.example"));
	// A host that merely begins with a loopback name, or hides behind one.
	CHECK_FALSE(IsLoopbackOrigin("http://127.0.0.1.example.com"));
	CHECK_FALSE(IsLoopbackOrigin("http://localhost.example.com:80"));
	CHECK_FALSE(IsLoopbackOrigin("http://localhost@bridge.example"));
	CHECK_FALSE(IsLoopbackOrigin("http://127.0.0.1:80/path"));
	CHECK_FALSE(IsLoopbackOrigin("http://127.0.0.1:"));
	CHECK_FALSE(IsLoopbackOrigin("http://127.0.0.1:80a"));
	CHECK_FALSE(IsLoopbackOrigin("http://127.0.0.2"));
	CHECK_FALSE(IsLoopbackOrigin("ftp://localhost"));
	CHECK_FALSE(IsLoopbackOrigin("localhost"));
}
