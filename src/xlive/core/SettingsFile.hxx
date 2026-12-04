// The sidecar's settings file as xlive reads it (Identity.hxx: the saved player name): it must name the file and
// version that EmberSettings.hxx writes (ember::settings::kFileName, kVersion). xlive links no sidecar code (D24), so the two are kept apart and the
// sidecar's SfxtEmberSettings test checks them equal at compile time.
#pragma once

namespace xlive {

constexpr const wchar_t* kSettingsFile = L"ember-settings.json";
constexpr int kSettingsVersion = 1;

} // namespace xlive
