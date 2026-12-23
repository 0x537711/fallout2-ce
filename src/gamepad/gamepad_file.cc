/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

// Atomic write for the library's user files (fallout-gamepad.json, -tuning.json, reports).

#include "gamepad_file.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fallout {

namespace {

    // The file the write must replace: path itself, or the destination of a symlink at path.
    bool resolveTarget(const std::string& path, std::string* target)
    {
#ifndef _WIN32
        struct stat st;
        if (lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
            // realpath() fails on a dangling link (ENOENT), which is an error here: renaming
            // over the link would replace it with a regular file.
            char* real = realpath(path.c_str(), nullptr);
            if (real == nullptr) {
                return false;
            }
            *target = real;
            free(real);
            return true;
        }
#endif
        *target = path;
        return true;
    }

    long processId()
    {
#ifdef _WIN32
        return static_cast<long>(_getpid());
#else
        return static_cast<long>(getpid());
#endif
    }

    bool syncFile(FILE* f)
    {
#ifdef _WIN32
        return _commit(_fileno(f)) == 0;
#else
        return fsync(fileno(f)) == 0;
#endif
    }

    bool replaceFile(const std::string& tmp, const std::string& target)
    {
#ifdef _WIN32
        // rename() fails on Windows when the target exists.
        return MoveFileExA(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        return rename(tmp.c_str(), target.c_str()) == 0;
#endif
    }

} // namespace

int gamepadAtomicWrite(const std::string& path, const char* data, size_t len, bool stopAfterTemp)
{
    if (path.empty()) {
        return 0;
    }
    std::string target;
    if (!resolveTarget(path, &target)) {
        return 0;
    }

    // Same directory as the target, so the rename never crosses filesystems. The pid keeps
    // parallel processes writing the same real file (dev-run shadows) off each other's temp.
    const std::string tmp = target + ".tmp-" + std::to_string(processId());

    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        return 0;
    }
    bool ok = len == 0 || (data != nullptr && fwrite(data, 1, len, f) == len);
    ok = fflush(f) == 0 && ok;
    ok = ok && syncFile(f);
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp.c_str());
        return 0;
    }

    if (stopAfterTemp) {
        return 0;
    }

    if (!replaceFile(tmp, target)) {
        remove(tmp.c_str());
        return 0;
    }
    return 1;
}

} // namespace fallout
