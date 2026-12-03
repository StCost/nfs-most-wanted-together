#pragma once
// The "Together" settings page (src/together.cpp): everything that doesn't need the game, so the tests
// cover it - the settings and their checks, the ini lines they are saved as, the keys the page reads and
// the Widescreen Fix line it rewrites.
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace TogetherUtil {

constexpr int kMaxName = 15;      // the hello packet carries 15 characters
constexpr int kMaxHost = 63;

// The name a player goes by (hello packet, the partner's standings and menus, the host's save folder): the
// alias of the career profile they play. Before a profile is loaded: the one loaded last ([Start]
// LastProfile), which the game loads again; with none of those yet, the old [Player] Name of an ini from
// before 1.7.6 (so a new PC can still get its save back from the host's folder of that name), else
// "Player". Printable ASCII only, at most 15 characters (the hello packet's room).
inline std::string CleanPlayerName(const std::string& in) {
    std::string o;
    for (unsigned char c : in) if (c >= 0x20 && c < 0x7F) o += (char)c;
    size_t a = o.find_first_not_of(' ');
    o = a == std::string::npos ? std::string() : o.substr(a);
    if ((int)o.size() > kMaxName) o.resize(kMaxName);
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
inline std::string PlayerName(const std::string& loadedProfile, const std::string& lastProfile, const std::string& legacyName) {
    for (const std::string* s : { &loadedProfile, &lastProfile, &legacyName }) {
        std::string n = CleanPlayerName(*s);
        if (!n.empty()) return n;
    }
    return "Player";
}

struct Settings {
    bool        host = true;
    std::string hostIp;
    std::string port = "47555";        // kept in the ini only (default 47555); not shown in menus
    bool        autoConnect = true;     // [Network] AutoConnect: host / join again by itself on the next start
    bool        overlay = false;
    bool        marker = true;          // [UI] FriendMarker: the partner's marker over their car
    bool        nameTags = true;        // [UI] NameTags: the players' 3-letter tags (marker, minimap, pursuit bars)
    bool        autoSave = true;        // [Career] AutoSave: save the career after races, milestones, pursuits
    bool        freeDrag = true;        // [Race] FreeDragSteering: drag races steer freely (no lanes)
};

inline std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// a.b.c.d, each 0-255
inline bool IsIPv4(const std::string& h) {
    int parts = 0; size_t i = 0;
    while (i <= h.size()) {
        size_t e = h.find('.', i); if (e == std::string::npos) e = h.size();
        std::string p = h.substr(i, e - i);
        if (p.empty() || p.size() > 3 || p.find_first_not_of("0123456789") != std::string::npos || atoi(p.c_str()) > 255) return false;
        ++parts; i = e + 1;
    }
    return parts == 4;
}

// "" when the settings can be saved, else what to fix (shown on the page)
inline std::string Validate(const Settings& s) {
    std::string p = Trim(s.port);
    if (p.empty() || p.size() > 5) return "The port must be a number from 1 to 65535.";
    for (char c : p) if (c < '0' || c > '9') return "The port must be a number from 1 to 65535.";
    long v = strtol(p.c_str(), nullptr, 10);
    if (v < 1 || v > 65535) return "The port must be a number from 1 to 65535.";
    if (!s.host) {
        std::string h = Trim(s.hostIp);
        if (h.empty()) return "Enter the host's IP address to join.";
        if ((int)h.size() > kMaxHost) return "The host's address is too long.";
        for (char c : h) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-'))
            return "The host's address may only use digits, letters, '.' and '-'.";
        if (h.find_first_not_of("0123456789.") == std::string::npos && !IsIPv4(h))   // all digits: must be a.b.c.d
            return "That IP address isn't valid (like 192.168.0.10).";
    }
    return "";
}

struct IniLine { const char* section; const char* key; std::string value; };
// What a save writes. HostIP only when joining: the host keeps whatever address was typed last time.
inline std::vector<IniLine> ToIni(const Settings& s) {
    std::vector<IniLine> v;
    v.push_back({ "Network", "Mode", s.host ? "host" : "client" });
    if (!s.host) v.push_back({ "Network", "HostIP", Trim(s.hostIp) });
    v.push_back({ "Network", "Port", std::to_string(strtol(Trim(s.port).c_str(), nullptr, 10)) });
    v.push_back({ "Network", "AutoConnect", s.autoConnect ? "1" : "0" });
    v.push_back({ "Debug", "Overlay", s.overlay ? "1" : "0" });
    v.push_back({ "UI", "FriendMarker", s.marker ? "1" : "0" });
    v.push_back({ "UI", "NameTags", s.nameTags ? "1" : "0" });
    v.push_back({ "Career", "AutoSave", s.autoSave ? "1" : "0" });
    v.push_back({ "Race", "FreeDragSteering", s.freeDrag ? "1" : "0" });
    v.push_back({ "UI", "TogetherSetupDone", "1" });
    return v;
}

// Changes that need a new connection
inline bool NetworkChanged(const Settings& a, const Settings& b) {
    return a.host != b.host || Trim(a.port) != Trim(b.port)
        || (!b.host && Trim(a.hostIp) != Trim(b.hostIp));
}

// DirectInput key code -> character for the text fields (US layout, whatever the Windows layout is: the
// address is plain ASCII). 0 = not a character key.
inline char DikToChar(uint8_t dik, bool shift) {
    static const char row1[] = "1234567890";                       // DIK_1 0x02 .. DIK_0 0x0B
    if (dik >= 0x02 && dik <= 0x0B) return row1[dik - 0x02];
    static const char q[] = "qwertyuiop";                          // 0x10..0x19
    static const char a[] = "asdfghjkl";                           // 0x1E..0x26
    static const char z[] = "zxcvbnm";                             // 0x2C..0x32
    char c = 0;
    if (dik >= 0x10 && dik <= 0x19) c = q[dik - 0x10];
    else if (dik >= 0x1E && dik <= 0x26) c = a[dik - 0x1E];
    else if (dik >= 0x2C && dik <= 0x32) c = z[dik - 0x2C];
    if (c) return shift ? (char)(c - 'a' + 'A') : c;
    switch (dik) {
    case 0x0C: return shift ? '_' : '-';   // DIK_MINUS
    case 0x34: return '.';                 // DIK_PERIOD
    case 0x53: return '.';                 // DIK_DECIMAL
    case 0x39: return ' ';                 // DIK_SPACE
    case 0x4A: return '-';                 // DIK_SUBTRACT
    case 0x52: return '0'; case 0x4F: return '1'; case 0x50: return '2'; case 0x51: return '3';   // numpad
    case 0x4B: return '4'; case 0x4C: return '5'; case 0x4D: return '6';
    case 0x47: return '7'; case 0x48: return '8'; case 0x49: return '9';
    }
    return 0;
}
// Which characters a field takes
enum class Field { Host, Port };
inline bool Accepts(Field f, char c) {
    if (f == Field::Port) return c >= '0' && c <= '9';
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
}
inline int MaxLen(Field f) { return f == Field::Host ? kMaxHost : 5; }
// Gamepad text entry: up / down step the last character through this list
inline char StepChar(Field f, char c, int dir) {
    static const char host[] = "0123456789.abcdefghijklmnopqrstuvwxyz-";
    static const char port[] = "0123456789";
    const char* set = f == Field::Host ? host : port;
    int n = (int)strlen(set);
    const char* p = strchr(set, c);
    int i = p && c ? (int)(p - set) : (dir > 0 ? -1 : 0);
    i = ((i + dir) % n + n) % n;
    return set[i];
}

// The Widescreen Fix's own SkipIntro = 1 skips every movie, the career's story movies too: set it to 0
// (keeping the rest of the line). Returns true if the line changed.
inline bool WidescreenFixLine(std::string& line) {
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line.size() - i < 9) return false;
    std::string head = line.substr(i, 9);
    for (char& c : head) c = (char)tolower((unsigned char)c);
    if (head != "skipintro") return false;
    size_t j = line.find_first_not_of(" \t", i + 9);
    if (j == std::string::npos || line[j] != '=') return false;
    size_t k = line.find_first_not_of(" \t", j + 1);
    if (k == std::string::npos || line[k] < '0' || line[k] > '9') return false;
    size_t e = k; while (e < line.size() && line[e] >= '0' && line[e] <= '9') ++e;
    if (line.substr(k, e - k) == "0") return false;
    line = line.substr(0, k) + "0" + line.substr(e);
    return true;
}

// Apply WidescreenFixLine to every line of an ini (CRLF kept). Returns true if anything changed.
inline bool PatchWidescreenFixIniText(std::string& all) {
    bool changed = false;
    std::string out;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t e = all.find('\n', pos);
        std::string line = all.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        bool cr = !line.empty() && line.back() == '\r';
        if (cr) line.pop_back();
        if (WidescreenFixLine(line)) changed = true;
        out += line;
        if (cr) out += '\r';
        if (e != std::string::npos) out += '\n';
        pos = e == std::string::npos ? all.size() : e + 1;
    }
    if (changed) all = std::move(out);
    return changed;
}

// The page's "Connected to ..." line: the players we are linked with (the partner first), each with its
// ping when known (< 0: none). One player reads as before; more are listed while they fit in maxLen,
// else the first one + how many more.
struct ConnPeer { std::string name; int pingMs = -1; };
inline std::string ConnectedText(const std::vector<ConnPeer>& peers, size_t maxLen = 64) {
    auto one = [](const ConnPeer& p) {
        std::string s = p.name.empty() ? std::string("the other player") : p.name;
        if (p.pingMs >= 0) s += " (" + std::to_string(p.pingMs) + " ms)";
        return s;
    };
    if (peers.empty()) return "Connected";
    std::string s = "Connected to " + one(peers[0]);
    if (peers.size() == 1) return s;
    std::string all = s;
    for (size_t i = 1; i < peers.size(); ++i) all += (i + 1 == peers.size() ? " and " : ", ") + one(peers[i]);
    if (all.size() <= maxLen) return all;
    return s + " + " + std::to_string(peers.size() - 1) + " more";
}

}  // namespace TogetherUtil
