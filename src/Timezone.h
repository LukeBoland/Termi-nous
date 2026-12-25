// Timezone validation, formatting, DST-aware local clock conversion, POSIX TZ env generation,
// and cloud-region timezone hints for remote sessions.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tn {

// True if `kind` represents a remote/host session type (ssh, rdp, vnc, telnet, serial, ftp, cloud, vm, remote).
bool IsRemoteKind(const std::string& kind);

// Validates a timezone specifier: empty (inherit default), "local"/"system", "UTC"/"GMT"/"Z",
// fixed offset ("UTC+9:30", "+09:30", "-05:00", "GMT+2"), IANA name ("America/New_York"),
// or (on Windows) a Windows registry timezone key name ("Eastern Standard Time").
// Rejects control characters and shell/CLI metacharacters.
bool ValidateTimezone(const std::string& tz);

// For the editors, what is wrong with a timezone typed there, or "": as ValidateTimezone, but an IANA name must also be
// one Windows knows. Not for loading, which would then drop a saved host for a zone newer than this Windows.
std::string TypedTimezoneError(const std::string& tz);

// Parses "UTC", "GMT", "Z", "UTC+9:30", "+09:30", "-05:00", "GMT-4" into signed minutes from UTC.
bool ParseFixedOffsetMinutes(const std::string& tz, int& offsetMinutesOut);

// Resolves the effective timezone for a session from its per-host override and the global default remoteTimezone.
// Explicit "local" or "system" on the host overrides a non-empty global default back to machine local time ("local").
// Returns "" if both are empty (meaning use machine local time without an explicit override).
std::string EffectiveTimezone(const std::string& hostTz, const std::string& defaultRemoteTz);

// Formats a UTC Unix timestamp (seconds since 1970-01-01T00:00:00Z) in `tz`.
// Returns false if `tz` cannot be resolved. When `includeDate` is true, formats "YYYY-MM-DD HH:MM";
// when false, formats "HH:MM".
bool FormatUnixTimeInTimezone(int64_t unixSeconds, const std::string& tz, std::string& out, bool includeDate = true);

// Formats a compact live clock badge for a pane header or status bar, e.g. "14:32 UTC",
// "08:02 America/New_York", "22:02 UTC+09:30", or "22:02 Local". Returns "" if `tz` is empty or invalid.
std::string FormatTimezoneClockBadge(int64_t nowUnixSeconds, const std::string& tz);
std::string FormatCurrentTimezoneBadge(const std::string& tz);

// Converts a validated timezone specifier into a safe POSIX/IANA TZ environment variable value
// (e.g. "UTC", "America/New_York", or POSIX-inverted "UTC-9:30" for ISO "UTC+09:30").
// Returns "" for empty, "local"/"system", or invalid specifiers.
std::string PosixTzValue(const std::string& tz);

// Suggests an IANA timezone for a common AWS, Azure, or GCP region/zone (e.g. "us-east-1" -> "America/New_York",
// "ap-southeast-2" -> "Australia/Sydney", "us-central1-a" -> "America/Chicago"). Returns "" if unknown.
std::string TimezoneForCloudRegion(const std::string& region);

// Common timezone choices for dropdown combo boxes (IANA names and UTC).
const std::vector<std::string>& CommonTimezones();

}  // namespace tn
