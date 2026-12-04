#include "PortAddresses.hxx"

#include "AddressRows.hxx"

namespace sfxt::game {
namespace {

using rows::Pick;
using rows::Sig;

// One signature array per CODE row.
#define CODE(group, field, steam, community, sig) constexpr auto kSig_##group##_##field = Sig(sig);
#define DATA(group, field, steam, community)
#define OFFSET(group, field, steam, community)
#include "PortAddresses.inc"
#undef CODE
#undef DATA
#undef OFFSET

constexpr PortAddresses Make(ExeBuild build) {
	const bool steam = build == ExeBuild::Steam;
	PortAddresses a;
#define CODE(group, field, s, c, sig) a.group.field = Code{Pick(steam, s, c), kSig_##group##_##field};
#define DATA(group, field, s, c) a.group.field = Global{Pick(steam, s, c)};
#define OFFSET(group, field, s, c) a.group.field = static_cast<std::uint32_t>(Pick(steam, s, c));
#include "PortAddresses.inc"
#undef CODE
#undef DATA
#undef OFFSET
	return a;
}

constexpr PortAddresses kSteam = Make(ExeBuild::Steam);
constexpr PortAddresses kCommunity = Make(ExeBuild::Community);

} // namespace

const PortAddresses& PortAddressesFor(ExeBuild build) {
	return build == ExeBuild::Steam ? kSteam : kCommunity;
}

} // namespace sfxt::game
