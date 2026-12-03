#include "Context.hxx"

namespace xlive {

Context& Context::Process() {
	static Context& context = *new Context;
	return context;
}

} // namespace xlive
