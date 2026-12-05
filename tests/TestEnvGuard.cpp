// Linked into every test executable (zterminal_add_test). The tests create,
// overwrite and delete sessions, groups and the vault in the zterminal config
// directory, which is $XDG_CONFIG_HOME/zterminal (core/ConfigPaths.hpp). ctest
// points XDG_CONFIG_HOME at <build>/tests/config-<test>. Run any other way
// (a test binary started by hand, from a debugger or an IDE), the tests would
// use and wipe the user's real configuration. So before anything else runs,
// any XDG_CONFIG_HOME that isn't a ctest test directory is replaced with a
// fresh temporary one.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace {

bool isTestConfigDir(const char *dir)
{
    return dir && std::strstr(dir, "/config-tst_") != nullptr;
}

[[maybe_unused]] const bool kGuarded = [] {
    if (isTestConfigDir(std::getenv("XDG_CONFIG_HOME"))) {
        return true;
    }
    const char *tmp = std::getenv("TMPDIR");
    std::string pattern = std::string(tmp && *tmp ? tmp : "/tmp") + "/zterminal-test-XXXXXX";
    if (!mkdtemp(pattern.data())) {
        std::fprintf(stderr, "Refusing to run: XDG_CONFIG_HOME is not a test directory and "
                             "no temporary one could be made. Run the tests with ctest.\n");
        std::_Exit(2);
    }
    const std::string dir = pattern + "/config-tst_manual";
    if (mkdir(dir.c_str(), 0700) != 0 || setenv("XDG_CONFIG_HOME", dir.c_str(), 1) != 0) {
        std::fprintf(stderr, "Refusing to run: can't set up %s. Run the tests with ctest.\n", dir.c_str());
        std::_Exit(2);
    }
    std::fprintf(stderr, "Not run by ctest: using XDG_CONFIG_HOME=%s, not your real config.\n", dir.c_str());
    return true;
}();

} // namespace
