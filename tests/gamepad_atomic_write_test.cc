// Standalone test for gamepadAtomicWrite (src/gamepad/gamepad_file.cc). POSIX only.
// Run from the repository root:
// c++ -std=c++17 -Isrc tests/gamepad_atomic_write_test.cc -o /tmp/gaw && /tmp/gaw
#include "../src/gamepad/gamepad_file.cc"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <fstream>
#include <sstream>
#include <string>

using fallout::gamepadAtomicWrite;

static std::string gRoot;

static std::string readAll(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static bool exists(const std::string& path)
{
    struct stat st;
    return lstat(path.c_str(), &st) == 0;
}

static bool isLink(const std::string& path)
{
    struct stat st;
    return lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

static int countTemps(const std::string& dir)
{
    int n = 0;
    DIR* d = opendir(dir.c_str());
    assert(d != nullptr);
    while (struct dirent* e = readdir(d)) {
        if (strstr(e->d_name, ".tmp-") != nullptr) {
            n++;
        }
    }
    closedir(d);
    return n;
}

static int put(const std::string& path, const std::string& text, bool stopAfterTemp = false)
{
    return gamepadAtomicWrite(path, text.data(), text.size(), stopAfterTemp);
}

// Enough of a JSON check for these fixtures: balanced braces, ends with '}'.
static bool looksLikeJson(const std::string& s)
{
    int depth = 0;
    for (char c : s) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        if (depth < 0) {
            return false;
        }
    }
    return depth == 0 && !s.empty() && s.find_last_not_of("\n ") != std::string::npos
        && s[s.find_last_not_of("\n ")] == '}';
}

static void testNewFile()
{
    const std::string p = gRoot + "/new.json";
    const std::string text = std::string("{\"a\":1}\n\0tail", 13);
    assert(put(p, text) == 1);
    assert(readAll(p) == text);
    assert(countTemps(gRoot) == 0);
}

static void testOverwrite()
{
    const std::string p = gRoot + "/over.json";
    assert(put(p, "{\"old\":true,\"padding\":\"long old content\"}\n") == 1);
    assert(put(p, "{\"new\":1}\n") == 1);
    assert(readAll(p) == "{\"new\":1}\n");
    assert(countTemps(gRoot) == 0);
}

static void testInterruptedAfterTemp()
{
    const std::string p = gRoot + "/interrupted.json";
    const std::string old = "{\"hold\":{\"scale\":1.0}}\n";
    assert(put(p, old) == 1);
    assert(put(p, "{\"hold\":{\"sca", true) == 0);
    assert(readAll(p) == old);
    assert(looksLikeJson(readAll(p)));
    const std::string tmp = p + ".tmp-" + std::to_string(getpid());
    assert(exists(tmp));
    assert(readAll(tmp) == "{\"hold\":{\"sca");
    remove(tmp.c_str());
}

static void testSymlink()
{
    const std::string realDir = gRoot + "/real";
    const std::string linkDir = gRoot + "/shadow";
    assert(mkdir(realDir.c_str(), 0755) == 0);
    assert(mkdir(linkDir.c_str(), 0755) == 0);
    const std::string real = realDir + "/x.json";
    const std::string link = linkDir + "/x.json";
    assert(put(real, "{\"v\":1}\n") == 1);
    assert(symlink(real.c_str(), link.c_str()) == 0);
    assert(put(link, "{\"v\":2}\n") == 1);
    assert(isLink(link));
    assert(readAll(real) == "{\"v\":2}\n");
    assert(countTemps(realDir) == 0);
    assert(countTemps(linkDir) == 0);
}

static void testReadOnlyDir()
{
    const std::string dir = gRoot + "/ro";
    assert(mkdir(dir.c_str(), 0755) == 0);
    const std::string p = dir + "/x.json";
    assert(put(p, "{\"v\":1}\n") == 1);
    assert(chmod(dir.c_str(), 0555) == 0);
    if (geteuid() == 0) {
        printf("  read-only dir: skipped (running as root)\n");
    } else {
        assert(put(p, "{\"v\":2}\n") == 0);
        assert(readAll(p) == "{\"v\":1}\n");
        assert(countTemps(dir) == 0);
    }
    assert(chmod(dir.c_str(), 0755) == 0);
}

static void testDanglingLink()
{
    const std::string link = gRoot + "/dangling.json";
    assert(symlink((gRoot + "/missing/none.json").c_str(), link.c_str()) == 0);
    assert(put(link, "{}") == 0);
    assert(isLink(link));
    assert(countTemps(gRoot) == 0);
}

int main()
{
    char tmpl[] = "/tmp/gaw-XXXXXX";
    assert(mkdtemp(tmpl) != nullptr);
    gRoot = tmpl;

    testNewFile();
    testOverwrite();
    testInterruptedAfterTemp();
    testSymlink();
    testReadOnlyDir();
    testDanglingLink();

    const std::string cmd = "rm -rf '" + gRoot + "'";
    (void)system(cmd.c_str());
    printf("gamepad_atomic_write_test: 6 cases passed\n");
    return 0;
}
