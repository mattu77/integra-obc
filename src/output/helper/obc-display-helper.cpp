// obc-display-helper (specs/output/outputs.md OO§7.2): marks a connected monitor as "not a
// desktop display", or removes that mark, so that the Wayland compositor stops using it and
// offers it to OBC Renderer for lease. Linux, run as root (the renderer starts it with pkexec).
//
//   obc-display-helper acquire <connector>   (DP-3, HDMI-A-1 …)
//   obc-display-helper release <connector>
//
// The mark is an EDID override in the kernel (debugfs dri/<card>/<connector>/edid_override):
// the monitor's own EDID with one more extension block that holds Microsoft's "specialized
// display" data block (version 3, not for desktop use), which the kernel turns into the
// connector's non-desktop property. The connector is then re-detected (status off, detect)
// so the compositor sees the change. Nothing is written to the monitor and nothing survives a
// restart of the machine.
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

bool validName(const std::string &n)
{
    if (n.empty() || n.size() > 32)
        return false;
    for (char c : n)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-')
            return false;
    return true;
}

// "/sys/class/drm/card<N>-<connector>" → N, or -1.
int cardOf(const std::string &connector, std::string *sysfs)
{
    DIR *d = opendir("/sys/class/drm");
    if (!d)
        return -1;
    int card = -1;
    while (dirent *e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.rfind("card", 0) != 0)
            continue;
        const size_t dash = name.find('-');
        if (dash == std::string::npos || name.substr(dash + 1) != connector)
            continue;
        card = std::atoi(name.substr(4, dash - 4).c_str());
        *sysfs = "/sys/class/drm/" + name;
        break;
    }
    closedir(d);
    return card;
}

std::vector<unsigned char> readFile(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

bool writeFile(const std::string &path, const void *data, size_t size)
{
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(data, 1, size, f) == size;
    return std::fclose(f) == 0 && ok;
}

unsigned char checksum(const unsigned char *block)
{
    unsigned sum = 0;
    for (int i = 0; i < 127; ++i)
        sum += block[i];
    return static_cast<unsigned char>((256 - sum % 256) % 256);
}

const unsigned char kMicrosoftOui[3] = {0x5c, 0x12, 0xca};

// Whether the EDID already has the "not for desktop use" block.
bool marked(const std::vector<unsigned char> &edid)
{
    for (size_t at = 128; at + 128 <= edid.size(); at += 128) {
        const unsigned char *b = edid.data() + at;
        if (b[0] != 0x02)
            continue;
        const int end = b[2] ? b[2] : 127;
        for (int i = 4; i + 1 < end && i < 127;) {
            const int tag = b[i] >> 5, len = b[i] & 31;
            if (tag == 3 && len == 21 && std::memcmp(b + i + 1, kMicrosoftOui, 3) == 0 && b[i + 4] == 3 && !(b[i + 5] & 0x40))
                return true;
            i += len + 1;
        }
    }
    return false;
}

void redetect(const std::string &sysfs)
{
    writeFile(sysfs + "/status", "off\n", 4);
    sleep(4);   // shorter and KWin may fold the two events into "nothing changed"
    writeFile(sysfs + "/status", "detect\n", 7);
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 3 || (std::strcmp(argv[1], "acquire") != 0 && std::strcmp(argv[1], "release") != 0)) {
        std::fprintf(stderr, "usage: obc-display-helper acquire|release <connector>\n");
        return 2;
    }
    const bool acquire = std::strcmp(argv[1], "acquire") == 0;
    const std::string connector = argv[2];
    if (!validName(connector)) {
        std::fprintf(stderr, "invalid connector name\n");
        return 2;
    }
    if (geteuid() != 0) {
        std::fprintf(stderr, "obc-display-helper must run as root\n");
        return 3;
    }
    std::string sysfs;
    const int card = cardOf(connector, &sysfs);
    if (card < 0) {
        std::fprintf(stderr, "no connector %s\n", connector.c_str());
        return 4;
    }
    const std::string overridePath = "/sys/kernel/debug/dri/" + std::to_string(card) + "/" + connector + "/edid_override";
    if (access(overridePath.c_str(), W_OK) != 0) {
        std::fprintf(stderr, "%s is not there (debugfs not mounted, or the driver has no EDID override)\n", overridePath.c_str());
        return 5;
    }
    if (!acquire) {
        if (!writeFile(overridePath, "reset", 5)) {
            std::fprintf(stderr, "the EDID override cannot be removed\n");
            return 6;
        }
        redetect(sysfs);
        std::printf("%s returned to the desktop\n", connector.c_str());
        return 0;
    }
    std::vector<unsigned char> edid = readFile(sysfs + "/edid");
    if (edid.size() < 128 || edid.size() % 128 != 0 || edid.size() != 128u * (1u + edid[126])) {
        std::fprintf(stderr, "%s has no monitor connected, or its EDID cannot be extended (%zu bytes)\n", connector.c_str(), edid.size());
        return 7;
    }
    if (marked(edid) && (edid[20] & 0x80)) {
        // Marked already; detect again in case the compositor missed it the first time.
        redetect(sysfs);
        std::printf("%s is already taken from the desktop\n", connector.c_str());
        return 0;
    }
    if (marked(edid)) {
        // A mark from an older helper on an analog EDID, which the kernel does not read: start
        // again from the monitor's own EDID.
        writeFile(overridePath, "reset", 5);
        redetect(sysfs);
        sleep(2);
        edid = readFile(sysfs + "/edid");
        if (edid.size() < 128 || edid.size() != 128u * (1u + edid[126]) || marked(edid)) {
            std::fprintf(stderr, "%s: the old mark cannot be removed\n", connector.c_str());
            return 7;
        }
    }
    if (edid[126] == 255) {
        std::fprintf(stderr, "the EDID has no room for another block\n");
        return 7;
    }
    edid[126] += 1;
    // The kernel reads the extension blocks only of an EDID that declares a digital input; a
    // monitor on an analog input (through a DisplayPort to VGA adapter) is declared digital.
    if (!(edid[20] & 0x80))
        edid[20] = 0x80;
    edid[127] = checksum(edid.data());
    unsigned char block[128] = {};
    block[0] = 0x02;       // CTA extension
    block[1] = 0x03;
    block[2] = 4 + 22;     // no detailed timings after the data block
    block[4] = (3 << 5) | 21; // vendor-specific data block, 21 bytes
    std::memcpy(block + 5, kMicrosoftOui, 3);
    block[8] = 3;          // version 3 …
    block[9] = 0;          // … not for desktop use
    block[127] = checksum(block);
    edid.insert(edid.end(), block, block + 128);
    if (!writeFile(overridePath, edid.data(), edid.size())) {
        std::fprintf(stderr, "the EDID override cannot be written\n");
        return 6;
    }
    redetect(sysfs);
    std::printf("%s taken from the desktop\n", connector.c_str());
    return 0;
}
