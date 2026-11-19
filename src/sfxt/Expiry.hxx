// What our server says of this build, from https://ember.fraccie.be/sfxt/compatibility.json:
// - every build: whether the server still works with it. The file lists the room builds (kBuild) it serves; a build
//   not on it is told so in the room screen, with where to get a newer one. It still tries: nothing is blocked.
// - a nightly (a test build) plays online for 7 days after it was built, by our server's clock (the answer's Date,
//   never this PC's). Until our server has answered, a nightly does not play online either (a blocked server would
//   otherwise lift it). Releases and local builds do not expire.
#pragma once
#include <string>

namespace sfxt::expiry {

// The room builds as compatibility.json names them: what our server (room list, codes) serves. Not Room.cxx kProtocol,
// the peers' own protocol, which changes without it (a peer of another protocol is refused in the room).
constexpr const char* kBuild = "sfxt-ember-1";

void Start();                 // first frame: asks our server (again every 30 s until it answers, then hourly)
bool OnlineAllowed();         // any thread: rooms may be made and joined
std::string Reason();         // why not, for the room screen ("" when allowed)
std::string Incompatible();   // our server no longer works with this build: what to tell the player ("" when it does)

} // namespace sfxt::expiry
