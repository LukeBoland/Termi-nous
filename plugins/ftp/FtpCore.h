// FTP's workings that don't need Windows: reading the server's replies, its passive mode addresses and folder
// listings (MLSD, and LIST as Unix and Windows servers print it), paths, and the saved sites.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::ftp {

// A reply: its three-digit code and its text, the lines of a multi-line reply joined with "\n".
struct Reply {
    int code = 0;
    std::string text;
    bool positive() const { return code >= 100 && code < 400; }
};

// Collects a reply from the lines the server sends ("230 Logged in", or "211-Features:" ... "211 End"). Feed it lines
// without their line ending; it returns true once the reply is whole, and starts afresh on the next line.
class ReplyReader {
public:
    bool Feed(const std::string& line, Reply& out);

private:
    int code_ = 0;   // of a multi-line reply under way
    std::string text_;
};

// "227 Entering Passive Mode (192,168,1,2,195,80)": the address and port. False if it isn't one.
bool ParsePasv(const std::string& text, std::string& host, int& port);
// "229 Entering Extended Passive Mode (|||50000|)": the port. False if it isn't one.
bool ParseEpsv(const std::string& text, int& port);
// "257 "/home/me" is the current directory": the folder, with doubled quotes made single. Empty if it can't be read.
std::string ParsePwd(const std::string& text);
// The features a FEAT reply lists, in upper case and without their parameters ("MLST", "UTF8", "EPSV").
std::vector<std::string> ParseFeatures(const std::string& text);

struct Entry {
    std::string name;
    bool folder = false;
    bool link = false;       // a symbolic link, from LIST (MLSD doesn't say what a link points at)
    bool hasSize = false;
    uint64_t size = 0;
    int64_t modified = -1;   // seconds since 1970, or -1 if not known
    bool modifiedUtc = false;  // MLSD's times are UTC; LIST's are the server's own clock, whatever its time zone
};

// One line of an MLSD listing ("type=file;size=12;modify=20240102030405; name"). False for the folder itself and its
// parent (type=cdir and pdir), and for a line that can't be read.
bool ParseMlsdLine(const std::string& line, Entry& out);
// One line of a LIST listing: Unix's "ls -l" ("drwxr-xr-x 2 me me 4096 Jan  2 03:04 docs") or Windows' IIS
// ("01-02-24  03:04AM  <DIR>  docs"). `now` (seconds since 1970) fills in the year Unix leaves out for files of the
// last six months. False for "total 12", ".", "..", and a line that can't be read.
bool ParseListLine(const std::string& line, int64_t now, Entry& out);
// A whole listing: its lines, read as MLSD or LIST, folders first and then by name.
std::vector<Entry> ParseListing(const std::string& text, bool mlsd, int64_t now);
// "20240102030405" (or with ".123" after it) as seconds since 1970; -1 if it isn't one.
int64_t ParseMlsdTime(const std::string& text);

// A name or path that can go on a command line to the server: no line breaks (which would start another command), and
// not empty.
bool SafeArgument(const std::string& s);
// Joins a remote folder and a name with "/".
std::string Join(const std::string& folder, const std::string& name);
// The folder a remote path is in: "/pub" for "/pub/file", "/" for "/pub".
std::string Parent(const std::string& path);

// How the connection is protected.
enum class Security {
    kExplicitTls,  // AUTH TLS on the usual port, required: no going on without it
    kImplicitTls,  // TLS from the start, usually port 990
    kNone,         // plain FTP: the password and files cross the network as they are
};

// A saved site, under "ftpSites" in settings.json. The password is never saved there: it is asked for, or read from
// the Secret Vault or Windows Credential Manager entry `passwordFrom` names.
struct Site {
    std::string name, host, user;  // an empty user logs in as "anonymous"
    int port = 21;
    Security security = Security::kExplicitTls;
    std::string folder;        // where to start, if not the login's own folder
    std::string certificate;   // the SHA-256 fingerprint of a certificate the user chose to trust for this site
    std::string passwordFrom;  // "vault:<name>" or "cred:<target>", or empty to ask
    bool production = false;
    std::string timezone;      // IANA/UTC timezone override for timestamps & display, or empty for default
    bool operator==(const Site&) const = default;
};

const char* SecurityName(Security s);  // "tls", "implicit", "none"
Security SecurityFromName(const std::string& name);
Json SiteToJson(const Site& s);
// False if it has no host, or its host or user can't be sent (a line break, a space in the host).
bool SiteFromJson(const Json& j, Site& out);
std::vector<Site> SitesFromJson(const Json& list);
Json SitesToJson(const std::vector<Site>& sites);

// "ab:cd:..." from the bytes of a fingerprint, as it is shown and saved.
std::string FormatFingerprint(const unsigned char* bytes, size_t size);

}  // namespace tn::ftp
