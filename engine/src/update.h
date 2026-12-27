// New versions of this program: finds out whether there is one, fetches and checks it, and puts it in the place of the one that runs.
//
// Of a program with a version number two run: the one that people start is the keeper of a second one, which does all the work and ends with
// kExchange as soon as a new version lies there, complete and checked. The keeper puts that in its place, starts it and watches it: if it
// does not answer, the one before comes back. All files lie in one folder, `updates` next to the program, because a file can only be moved
// at one stroke on the same disk. Whenever the power fails, a program that starts is left. Before the name of the program stands what it is:
//   part-  being written (an archive is never written at all)      new-  complete and checked, but not in use
//   old-   the one before, until the new one has answered          previous-  the same afterwards, until the next update
//   gone-  one that Windows cannot remove, as it still runs. This, part- and new- are removed at the next start.
// On Windows there is no program between two of the steps; start.bat then takes old- back.
//
// A keeper can be older or newer than what it keeps, so this must stay as it is: the exit code; the options --kept=ID (the process of the
// keeper), --at=PORT (where the page is open already) and --after=failed (the new version did not answer); the names above, and the file
// `ready` in that folder, which holds the port once the chat answers, or 0 while a person is being asked something. `settings` lies there, too.
// A keeper that says --again=1 also starts the same program anew when it ends with kAgain, and watches that likewise. One that does not, an
// older one, gets a copy of the program as if it were a new version.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

#include "json.h"

namespace mk::update {

constexpr int kExchange = 75, kAgain = 76;
std::string version();  // of this program: 1.2.3 if it was built from a release, otherwise the commit, or nothing
using Numbers = std::array<int, 3>;
std::optional<Numbers> numbers(const std::string& version);  // of 1.2.3 and nothing else

struct Release { std::string version, tag, sha256; uint64_t size = 0; Json changes = Json::array(); };  // changes: of all versions that are new to us, newest first: [{version, date, changes: [text]}]
std::optional<Release> newest(const Json& releases, const std::string& than, const std::string& archive);  // releases: as GitHub lists them

// The keeper. Returns the exit code, or nothing if this program has to do the work itself: it was built from no release, or another one is the keeper.
std::optional<int> keep(const std::vector<std::string>& args);

// What is kept. All of these do nothing in a program that is not.
void begin(const std::map<std::string, std::string>& options);
void asking();                                                  // a person, and that can take time
void serving(int port, const std::function<bool()>& idle);      // the chat answers; idle: nothing is being written
bool page_is_open();
std::optional<Json> state();                                    // {step: none|offered|loading|waiting, check, auto} and version, changes, done, why
void change(const Json& wish);                                  // {install: true}, {check: true|false} or {auto: true|false}
bool again(const std::string& why);                                                // starts the program anew as soon as nothing is being written; false: nobody is there to do so
void same_version();                                            // it was no new version that did not answer
std::shared_lock<std::shared_mutex> question();                 // to be held while a question is put: after the last look whether anything is being written, there must come none

}  // namespace mk::update
