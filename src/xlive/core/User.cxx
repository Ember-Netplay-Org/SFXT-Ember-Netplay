#include "User.hxx"

#include <utility>

namespace xlive {

bool UserModule::PollChanged(PollKey key, DWORD user, uint64_t value) {
	std::lock_guard<std::mutex> hold(lock_);
	auto [slot, added] = polled_.try_emplace({key, user}, value);
	if (added) return true;
	if (slot->second == value) return false;
	slot->second = value;
	return true;
}

bool UserModule::SetContext(DWORD user, DWORD id, DWORD value) {
	if (user >= kMaxLocalUsers) return false;
	std::lock_guard<std::mutex> hold(lock_);
	auto [slot, added] = contexts_.try_emplace({user, id}, value);
	if (added) return true;
	if (slot->second == value) return false;
	slot->second = value;
	return true;
}

bool UserModule::SetProperty(DWORD user, DWORD id, const void* bytes, DWORD size) {
	if (user >= kMaxLocalUsers) return false;
	const uint8_t* begin = static_cast<const uint8_t*>(bytes);
	std::vector<uint8_t> value;
	if (begin && size) value.assign(begin, begin + size);
	std::lock_guard<std::mutex> hold(lock_);
	auto [slot, added] = properties_.try_emplace({user, id}, value);
	if (added) return true;
	if (slot->second == value) return false;
	slot->second = std::move(value);
	return true;
}

HANDLE UserModule::CreateListener(ULONGLONG areas) {
	HANDLE h = handles_.Allocate(HandleKind::Listener);
	notifications_.AddListener(h, areas);
	return h;
}

bool UserModule::NotifyNext(HANDLE listener, DWORD filter, DWORD* id, ULONG_PTR* param) {
	return notifications_.Next(listener, filter, id, param);
}

bool UserModule::Close(HANDLE h) {
	if (!handles_.KindOf(h)) return false;
	notifications_.RemoveListener(h);
	return handles_.Free(h);
}

UserModule* CurrentUsers() {
	Context* context = Context::Current();
	return context ? context->users : nullptr;
}

UserModule* CreateUserModule(Context& context) {
	auto* module = new UserModule(context);
	context.users = module;
	return module;
}

void DestroyUserModule(UserModule* module) {
	if (!module) return;
	Context& context = module->context();
	if (context.users == module) context.users = nullptr;
	delete module;
}

} // namespace xlive
