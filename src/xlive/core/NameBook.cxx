#include "NameBook.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace xlive {
namespace {

bool SameName(const std::string& a, const std::string& b) {
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		return (x >= 'A' && x <= 'Z' ? x + 32 : x) == (y >= 'A' && y <= 'Z' ? y + 32 : y);
	});
}

} // namespace

bool IsBookName(const std::string& name) {
	return !name.empty() && name.size() <= 15 &&
		std::all_of(name.begin(), name.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

void NameBook::Open(const std::wstring& path) {
	std::string text;
	if (std::ifstream file(path, std::ios::binary); file) {
		std::ostringstream all;
		all << file.rdbuf();
		text = all.str();
	}
	Parse(text);
	std::lock_guard<std::mutex> hold(lock_);
	path_ = path;
}

bool NameBook::Note(uint64_t xuid, const std::string& name, int64_t now) {
	if (!xuid || !IsBookName(name)) return false;
	std::lock_guard<std::mutex> hold(lock_);
	Entry& entry = entries_[xuid];
	const bool changed = entry.name != name;
	entry.name = name;
	entry.seen = now;
	if (!changed) return false;
	DropOldest();
	Save();
	return true;
}

std::optional<std::string> NameBook::Find(uint64_t xuid) const {
	std::lock_guard<std::mutex> hold(lock_);
	const auto it = entries_.find(xuid);
	if (it == entries_.end()) return std::nullopt;
	return it->second.name;
}

std::optional<uint64_t> NameBook::FindByName(const std::string& name) const {
	std::lock_guard<std::mutex> hold(lock_);
	std::optional<uint64_t> best;
	int64_t bestSeen = 0;
	for (const auto& [xuid, entry] : entries_) {
		if (SameName(entry.name, name) && (!best || entry.seen > bestSeen)) {
			best = xuid;
			bestSeen = entry.seen;
		}
	}
	return best;
}

size_t NameBook::Size() const {
	std::lock_guard<std::mutex> hold(lock_);
	return entries_.size();
}

std::string NameBook::Text() const {
	std::lock_guard<std::mutex> hold(lock_);
	return TextLocked();
}

std::string NameBook::TextLocked() const {
	// Oldest first, so the file reads as a history and two saves of one book are the same bytes.
	std::vector<std::pair<uint64_t, const Entry*>> sorted;
	for (const auto& [xuid, entry] : entries_) sorted.emplace_back(xuid, &entry);
	std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
		return a.second->seen != b.second->seen ? a.second->seen < b.second->seen : a.first < b.first;
	});
	std::string text;
	char line[64];
	for (const auto& [xuid, entry] : sorted) {
		std::snprintf(line, sizeof line, "%016llx\t%s\t%lld\n", static_cast<unsigned long long>(xuid), entry->name.c_str(),
			static_cast<long long>(entry->seen));
		text += line;
	}
	return text;
}

void NameBook::Parse(const std::string& text) {
	std::lock_guard<std::mutex> hold(lock_);
	entries_.clear();
	std::istringstream lines(text);
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t tab1 = line.find('\t'), tab2 = tab1 == std::string::npos ? tab1 : line.find('\t', tab1 + 1);
		if (tab2 == std::string::npos || tab1 != 16) continue;
		char* end = nullptr;
		const uint64_t xuid = std::strtoull(line.substr(0, 16).c_str(), &end, 16);
		if (!end || *end) continue;
		const std::string name = line.substr(tab1 + 1, tab2 - tab1 - 1);
		const int64_t seen = std::strtoll(line.c_str() + tab2 + 1, nullptr, 10);
		if (!xuid || !IsBookName(name)) continue;
		Entry& entry = entries_[xuid];
		if (seen >= entry.seen) entry = {name, seen};
	}
	DropOldest();
}

void NameBook::DropOldest() {
	while (entries_.size() > kNameBookCap) {
		auto oldest = entries_.begin();
		for (auto it = entries_.begin(); it != entries_.end(); ++it)
			if (it->second.seen < oldest->second.seen) oldest = it;
		entries_.erase(oldest);
	}
}

void NameBook::Save() const {
	if (path_.empty()) return;
	const std::wstring temp = path_ + L".tmp";
	{
		std::ofstream file(temp, std::ios::binary | std::ios::trunc);
		if (!file) return;
		file << TextLocked();
		if (!file) return;
	}
	MoveFileExW(temp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

} // namespace xlive
