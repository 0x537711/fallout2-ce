/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef FALLOUT_GAMEPAD_FILE_H
#define FALLOUT_GAMEPAD_FILE_H

// Atomic file write for the library's write_file host callback. No engine includes, so the
// standalone test (tests/gamepad_atomic_write_test.cc) can compile it on its own.

#include <stddef.h>

#include <string>

namespace fallout {

// Writes data to path so that path holds either its old content or all of data, never a part:
// the data goes to "<target>.tmp-<pid>" in the target's directory, is synced, then renamed over
// the target. On POSIX a symlink at path is resolved first, so the link's destination is
// replaced and the link stays; a dangling link is an error. Returns 1 on success, 0 on failure
// (the target is then untouched and the temp file removed).
// stopAfterTemp: test hook; write and sync the temp file, then return 0 without renaming.
int gamepadAtomicWrite(const std::string& path, const char* data, size_t len, bool stopAfterTemp = false);

} // namespace fallout

#endif /* FALLOUT_GAMEPAD_FILE_H */
