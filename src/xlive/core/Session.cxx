#include "Session.hxx"

#include <algorithm>
#include <ctime>
#include <cstring>

namespace xlive {
namespace {

template <typename T>
std::vector<uint8_t> BytesOf(const T& value) {
	const uint8_t* p = reinterpret_cast<const uint8_t*>(&value);
	return std::vector<uint8_t>(p, p + sizeof value);
}

std::vector<uint8_t> BytesOf(const void* data, DWORD size) {
	if (!data || !size) return {};
	const uint8_t* p = static_cast<const uint8_t*>(data);
	return std::vector<uint8_t>(p, p + size);
}

void AddMember(LocalSession& session, XUID xuid, bool privateSlot) {
	for (SessionMember& m : session.members) {
		if (m.xuid == xuid) {
			m.privateSlot = privateSlot;
			return;
		}
	}
	session.members.push_back(SessionMember{xuid, privateSlot});
}

void RemoveMember(LocalSession& session, XUID xuid) {
	auto& members = session.members;
	members.erase(std::remove_if(members.begin(), members.end(), [xuid](const SessionMember& m) { return m.xuid == xuid; }),
		members.end());
}

} // namespace

link::SessionProperty PropertyFromUserData(DWORD propertyId, const XUSER_DATA& data) {
	link::SessionProperty p;
	p.id = propertyId;
	p.type = data.type;
	switch (data.type) {
	case XUSER_DATA_TYPE_CONTEXT:
	case XUSER_DATA_TYPE_INT32: p.value = BytesOf(data.nData); break;
	case XUSER_DATA_TYPE_INT64: p.value = BytesOf(data.i64Data); break;
	case XUSER_DATA_TYPE_DOUBLE: p.value = BytesOf(data.dblData); break;
	case XUSER_DATA_TYPE_FLOAT: p.value = BytesOf(data.fData); break;
	case XUSER_DATA_TYPE_DATETIME: p.value = BytesOf(data.ftData); break;
	case XUSER_DATA_TYPE_UNICODE: p.value = BytesOf(data.string.pwszData, data.string.cbData); break;
	case XUSER_DATA_TYPE_BINARY: p.value = BytesOf(data.binary.pbData, data.binary.cbData); break;
	default: break;   // NULL and unknown types carry no value
	}
	return p;
}

link::SessionProperty PropertyFromBytes(DWORD propertyId, DWORD cbValue, const void* pvValue) {
	link::SessionProperty p;
	p.id = propertyId;
	p.type = PropertyTypeOf(propertyId);
	p.value = BytesOf(pvValue, cbValue);
	return p;
}

SessionModule::SessionModule(Context& context) : context_(context) {
	std::random_device seed;
	random_.seed((static_cast<uint64_t>(seed()) << 32) ^ seed() ^ reinterpret_cast<uintptr_t>(this));
}

SessionModule::~SessionModule() {
	{
		std::lock_guard<std::mutex> hold(lock_);
		stopping_ = true;
	}
	roomChanged_.notify_all();
	for (std::thread& t : waiters_) t.join();   // each finishes its search (its wait is cut short) and completes it
}

bool SessionModule::PollChanged(PollKey key, DWORD user, uint64_t value) {
	std::lock_guard<std::mutex> hold(lock_);
	auto [slot, added] = polled_.try_emplace({key, user}, value);
	if (added) return true;
	if (slot->second == value) return false;
	slot->second = value;
	return true;
}

bool SessionModule::SetContext(DWORD user, DWORD id, DWORD value) {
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

bool SessionModule::SetProperty(DWORD user, const link::SessionProperty& property) {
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

UserData SessionModule::UserDataOf(DWORD user) const {
	std::lock_guard<std::mutex> hold(lock_);
	return user < kMaxLocalUsers ? users_[user] : UserData{};
}

HANDLE SessionModule::CreateListener(ULONGLONG areas) {
	HANDLE h = handles_.Allocate(HandleKind::Listener);
	notifications_.AddListener(h, areas);
	return h;
}

bool SessionModule::NotifyNext(HANDLE listener, DWORD filter, DWORD* id, ULONG_PTR* param) {
	return notifications_.Next(listener, filter, id, param);
}

bool SessionModule::Close(HANDLE h) {
	std::optional<HandleKind> kind = handles_.KindOf(h);
	if (!kind) return false;
	if (*kind == HandleKind::Listener) {
		notifications_.RemoveListener(h);
	} else {
		Advert advert;
		{
			std::lock_guard<std::mutex> hold(lock_);
			auto it = sessions_.find(h);
			if (it != sessions_.end()) {
				// Closing without Delete still ends the advertisement: nobody could join it any more.
				if (it->second.host && !it->second.deleted) advert.del = it->second.info.sessionID;
				sessions_.erase(it);
			}
		}
		Publish(advert);
	}
	return handles_.Free(h);
}

DWORD SessionModule::Create(DWORD flags, DWORD user, DWORD maxPublic, DWORD maxPrivate, ULONGLONG* nonce,
	XSESSION_INFO* info, HANDLE* handle) {
	if (!info || !handle || user >= kMaxLocalUsers) return ERROR_INVALID_PARAMETER;
	LocalSession session;
	session.userIndex = user;
	session.flags = flags;
	session.maxPublic = maxPublic;
	session.maxPrivate = maxPrivate;
	session.host = (flags & kSessionHost) != 0;
	Advert advert;
	HANDLE h = handles_.Allocate(HandleKind::Session);
	{
		std::lock_guard<std::mutex> hold(lock_);
		do session.nonce = random_(); while (session.nonce == 0);
		// A host makes the session's identity; a joiner was handed the host's in pInfo (from a search result).
		if (session.host) NewHostKeys(*info);
		session.info = *info;
		if (session.host) advert.put = RecordOf(session);
		sessions_[h] = session;
		lastCreated_ = h;
	}
	*handle = h;
	if (nonce) *nonce = session.nonce;
	Publish(advert);
	return ERROR_SUCCESS;
}

DWORD SessionModule::JoinLocal(HANDLE h, DWORD count, const DWORD* users, const BOOL* privateSlots) {
	if (count && !users) return ERROR_INVALID_PARAMETER;
	return Mutate(h, [&](LocalSession& s) {
		for (DWORD i = 0; i < count; ++i) {
			// Only user 0 is signed in; the others have no XUID to join with.
			if (XUID xuid = LocalXuid(users[i])) AddMember(s, xuid, privateSlots && privateSlots[i]);
		}
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::JoinRemote(HANDLE h, DWORD count, const XUID* xuids, const BOOL* privateSlots) {
	if (count && !xuids) return ERROR_INVALID_PARAMETER;
	// Never refused for want of slots: the game over-fills the private ones (XLLN warned "private (2/1)" and the match
	// went on, XLIVE_API §6, D12). Fullness is the bridge's business (D9).
	return Mutate(h, [&](LocalSession& s) {
		for (DWORD i = 0; i < count; ++i) AddMember(s, xuids[i], privateSlots && privateSlots[i]);
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::LeaveLocal(HANDLE h, DWORD count, const DWORD* users) {
	if (count && !users) return ERROR_INVALID_PARAMETER;
	return Mutate(h, [&](LocalSession& s) {
		for (DWORD i = 0; i < count; ++i) {
			if (XUID xuid = LocalXuid(users[i])) RemoveMember(s, xuid);
		}
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::LeaveRemote(HANDLE h, DWORD count, const XUID* xuids) {
	if (count && !xuids) return ERROR_INVALID_PARAMETER;
	// An unknown XUID is not an error: the game leaves members it may never have joined.
	return Mutate(h, [&](LocalSession& s) {
		for (DWORD i = 0; i < count; ++i) RemoveMember(s, xuids[i]);
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::Modify(HANDLE h, DWORD flags, DWORD maxPublic, DWORD maxPrivate) {
	return Mutate(h, [&](LocalSession& s) {
		s.flags = flags;
		s.maxPublic = maxPublic;
		s.maxPrivate = maxPrivate;
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::Start(HANDLE h) {
	// Legal again without an End: the trace has 6 Starts on one handle (XLIVE_API §6).
	return Mutate(h, [](LocalSession& s) {
		s.started = true;
		++s.startCount;
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::End(HANDLE h) {
	return Mutate(h, [](LocalSession& s) {
		s.started = false;
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::Delete(HANDLE h) {
	return Mutate(h, [](LocalSession& s) {
		s.deleted = true;
		s.started = false;
		s.members.clear();
		return DWORD{ERROR_SUCCESS};
	});
}

DWORD SessionModule::MigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info) {
	if (!info) return ERROR_INVALID_PARAMETER;
	return Mutate(h, [&](LocalSession& s) {
		if (user < kMaxLocalUsers) {
			// We become the host: a new identity with our address, which the game sends on in its MigrateRequest.
			NewHostKeys(s.info);
			s.host = true;
			s.flags |= kSessionHost;
			*info = s.info;
		} else if (user == kUserIndexNone) {
			// Another member is the new host and pInfo is its session: follow it.
			s.info = *info;
			s.host = false;
			s.flags &= ~kSessionHost;
		} else {
			return DWORD{ERROR_INVALID_PARAMETER};
		}
		return DWORD{ERROR_SUCCESS};
	});
}

std::vector<XUID> SessionModule::MemberXuids(HANDLE h) const {
	std::lock_guard<std::mutex> hold(lock_);
	std::vector<XUID> xuids;
	auto it = sessions_.find(h);
	if (it == sessions_.end()) return xuids;
	for (const SessionMember& m : it->second.members) xuids.push_back(m.xuid);
	return xuids;
}

std::optional<LocalSession> SessionModule::SessionOf(HANDLE h) const {
	std::lock_guard<std::mutex> hold(lock_);
	auto it = sessions_.find(h);
	if (it == sessions_.end()) return std::nullopt;
	return it->second;
}

HANDLE SessionModule::LastCreated() const {
	std::lock_guard<std::mutex> hold(lock_);
	return lastCreated_;
}

std::optional<link::SessionRecord> SessionModule::AdvertOf(HANDLE h) const {
	std::lock_guard<std::mutex> hold(lock_);
	auto it = sessions_.find(h);
	if (it == sessions_.end() || !it->second.host || it->second.deleted) return std::nullopt;
	return RecordOf(it->second);
}

std::vector<RemoteSession> SessionModule::RoomSessions() const {
	std::lock_guard<std::mutex> hold(lock_);
	return room_;
}

void SessionModule::OnMember(const link::Member& member) {
	// The bridge's names are already the room's NAME rule (printable ASCII, 15 at most); the book checks again. No log
	// line: the MEMBER line already names the player, and the replayed traces hold the sequence of lines.
	if (member.up) names_.Note(member.xuid, member.name, static_cast<int64_t>(time(nullptr)));
}

void SessionModule::OnSeat(const link::Seat&) {
	names_.Note(context_.id.xuid, context_.Name(), static_cast<int64_t>(time(nullptr)));
	// A new seat is a new room view (the link came back): the old room's advertisements are gone with it.
	{
		std::lock_guard<std::mutex> hold(lock_);
		room_.clear();
		invite_.reset();
	}
	roomChanged_.notify_all();
}

void SessionModule::OnLinkDown() {
	{
		std::lock_guard<std::mutex> hold(lock_);
		room_.clear();
		invite_.reset();
	}
	roomChanged_.notify_all();
}

void SessionModule::OnSession(uint8_t hostSeat, const link::SessionRecord& record) {
	bool known = false;
	{
		std::lock_guard<std::mutex> hold(lock_);
		for (RemoteSession& r : room_) {
			if (r.hostSeat == hostSeat && r.record.xnkid == record.xnkid) {
				r.record = record;
				known = true;
				break;
			}
		}
		if (!known) room_.push_back(RemoteSession{hostSeat, record});
	}
	// A new advertisement is news for a search waiting on the room host (XLIVE_API §6.2); the log says when it came.
	// Not for this xlive's own advertisement, which the room echoes back (it is never a result here).
	const std::optional<MemberRecord> self = context_.members.Self();
	if (!known && !(self && self->seat == hostSeat))
		context_.log.Printf("room session from seat %u flags 0x%08x (cached)", hostSeat, record.flags);
	roomChanged_.notify_all();
}

void SessionModule::OnSessionDel(uint8_t hostSeat, const XNKID& xnkid) {
	{
		std::lock_guard<std::mutex> hold(lock_);
		room_.erase(std::remove_if(room_.begin(), room_.end(),
			[&](const RemoteSession& r) { return r.hostSeat == hostSeat && r.record.xnkid == xnkid; }), room_.end());
		if (invite_ && invite_->hostInfo.sessionID == xnkid) invite_.reset();   // the invite's session is gone
	}
	roomChanged_.notify_all();
}

DWORD SessionModule::Mutate(HANDLE h, const std::function<DWORD(LocalSession&)>& op) {
	Advert advert;
	DWORD result = ERROR_SUCCESS;
	{
		std::lock_guard<std::mutex> hold(lock_);
		LocalSession* session = FindLive(h);
		if (!session) return ERROR_INVALID_HANDLE;
		const bool wasHost = session->host;
		const XNKID previousId = session->info.sessionID;
		result = op(*session);
		advert = AdvertFor(*session, wasHost, previousId);
	}
	Publish(advert);
	return result;
}

LocalSession* SessionModule::FindLive(HANDLE h) {
	auto it = sessions_.find(h);
	if (it == sessions_.end() || it->second.deleted) return nullptr;
	return &it->second;
}

HANDLE SessionModule::HostHandleOf(const XNKID& xnkid) const {
	std::lock_guard<std::mutex> hold(lock_);
	for (const auto& entry : sessions_) {
		const LocalSession& s = entry.second;
		if (s.host && !s.deleted && s.info.sessionID == xnkid) return entry.first;
	}
	return nullptr;
}

SessionModule::Advert SessionModule::AdvertFor(const LocalSession& session, bool wasHost, const XNKID& previousId) const {
	Advert advert;
	const bool advertised = session.host && !session.deleted;
	// The room keys a record by (host seat, xnkid): a migration to a new XNKID or a handover withdraws the old one.
	if (wasHost && (!advertised || previousId != session.info.sessionID)) advert.del = previousId;
	if (advertised) advert.put = RecordOf(session);
	return advert;
}

void SessionModule::Publish(const Advert& advert) {
	ITransport* transport = context_.transport;
	if (!transport) return;
	if (advert.del) transport->SessionDel(*advert.del);
	if (advert.put) transport->SessionPut(*advert.put);
}

link::SessionRecord SessionModule::RecordOf(const LocalSession& session) const {
	link::SessionRecord r;
	r.xnkid = session.info.sessionID;
	r.xnkey = session.info.keyExchangeKey;
	r.flags = session.flags;
	r.maxPublic = session.maxPublic;
	r.maxPrivate = session.maxPrivate;
	for (const SessionMember& m : session.members) ++(m.privateSlot ? r.filledPrivate : r.filledPublic);
	r.startCount = session.startCount;
	r.qosEnabled = session.qosEnabled;
	r.qos = session.qosData;
	r.contexts = users_[session.userIndex].contexts;
	r.properties = users_[session.userIndex].properties;
	return r;
}

void SessionModule::NewHostKeys(XSESSION_INFO& info) {
	uint64_t id = random_();
	std::memcpy(info.sessionID.ab, &id, sizeof id);
	info.sessionID.ab[0] = static_cast<BYTE>(kXnkidOnlinePeer | (info.sessionID.ab[0] & kXnkidRandomMask));
	for (size_t at = 0; at < sizeof info.keyExchangeKey.ab; at += sizeof(uint64_t)) {
		uint64_t key = random_();
		std::memcpy(info.keyExchangeKey.ab + at, &key, sizeof key);
	}
	info.hostAddress = SelfXnAddr();
}

XNADDR SessionModule::SelfXnAddr() const {
	// BETA4: the same identity XNADDR XNetGetTitleXnAddr answers and every member's record holds, seated or not.
	std::optional<MemberRecord> self = context_.members.Self();
	return self ? self->xnaddr : IdentityXnAddr(context_.id.xuid);
}

XUID SessionModule::LocalXuid(DWORD user) const { return user == 0 ? context_.id.xuid : 0; }

SessionModule* CurrentSessions() {
	Context* context = Context::Current();
	return context ? context->sessions : nullptr;
}

SessionModule* CreateSessionModule(Context& context) {
	auto* module = new SessionModule(context);
	context.AddListener(module);
	context.sessions = module;
	return module;
}

void DestroySessionModule(SessionModule* module) {
	if (!module) return;
	Context& context = module->context();
	context.RemoveListener(module);
	if (context.sessions == module) context.sessions = nullptr;
	delete module;
}

} // namespace xlive
