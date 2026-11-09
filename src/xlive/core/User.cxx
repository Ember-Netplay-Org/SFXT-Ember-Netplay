#include "User.hxx"

namespace xlive {

link::SessionProperty PropertyFromBytes(DWORD propertyId, DWORD cbValue, const void* pvValue) {
	link::SessionProperty p;
	p.id = propertyId;
	p.type = PropertyTypeOf(propertyId);
	if (pvValue && cbValue) {
		const uint8_t* bytes = static_cast<const uint8_t*>(pvValue);
		p.value.assign(bytes, bytes + cbValue);
	}
	return p;
}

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
	auto& contexts = users_[user].contexts;
	for (link::SessionContext& c : contexts) {
		if (c.id != id) continue;
		if (c.value == value) return false;
		c.value = value;
		return true;
	}
	contexts.push_back(link::SessionContext{id, value});
	return true;
}

bool UserModule::SetProperty(DWORD user, const link::SessionProperty& property) {
	if (user >= kMaxLocalUsers) return false;
	std::lock_guard<std::mutex> hold(lock_);
	auto& properties = users_[user].properties;
	for (link::SessionProperty& p : properties) {
		if (p.id != property.id) continue;
		if (p.type == property.type && p.value == property.value) return false;
		p = property;
		return true;
	}
	properties.push_back(property);
	return true;
}

UserData UserModule::UserDataOf(DWORD user) const {
	std::lock_guard<std::mutex> hold(lock_);
	return user < kMaxLocalUsers ? users_[user] : UserData{};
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
