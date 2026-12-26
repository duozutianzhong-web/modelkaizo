# easy-start: from a double click to the open chat page

Aim: someone without programming knowledge uses this on a Windows or Linux PC. One start file per system finds or downloads the program; RAM, disk and CPU are checked; the model is downloaded after a question (size, licence, time), continued when broken off, checked, converted; the browser opens; a second start takes seconds. No administrator rights, no weakening of system protection, nothing silent, plain Japanese. Do not edit README.md. The lead publishes releases.

State: one wip commit 7a486ee on 68898f6 (`easy-start.patch`; branch worktree-agent-a0b613ef4b93a883a). Split it into three commits before reporting: `start` command with hub.*/platform helpers/tests; start files with guide; release workflow with static linking and THIRD_PARTY.md.

## What there is
- `engine/src/hub.{h,cpp}`: look_up, download, convert, SHA-256, pieces, default_folder. Prints and asks nothing; errors for the user are `Stopped`.
- `engine/src/start.{h,cpp}`: the questions in the console, settings.txt, second window -> running chat. `modelkaizo` without arguments = `modelkaizo start`.
- `platform`: utf8(), utf8_args, read_line (ReadConsoleW), available_ram_bytes, open_browser, claim_folder. `serve(..., guided)`: next free port of 20, opens the browser. `pack`: progress callback. `main`: after a failed `start` a Japanese line before the engine's (English) error.
- `start.bat` (UTF-8 without BOM, CRLF, no labels or blocks), `start.sh`, `docs/はじめかた.md`, `.gitattributes`.
- `.github/workflows/release.yml`: tag v* -> build.yml -> archives -> DRAFT release. `build.yml`: `-static` on Linux, start test, `help` instead of no argument for qemu (no argument now means `start`).
- `engine/tests/start/run.py PROGRAM` (numpy, gguf): local fake hub; also tests start.sh/start.bat.

## Tested
The build of 08:33, BEFORE the split into hub.* and before the rebase onto 68898f6, Linux static:
- start test 10/10 (build of 08:22; after it only the points of the next line changed)
- by hand with the real hub and a 19MB model: curl and wget, question, checksum, conversion, page opened through a fake xdg-open, second window, next start, settings.txt written only after the model has opened; missing curl and wget; refusal when the disk is too small (Qwen4 needs 45.0GB while working)
- interrupted halfway like Ctrl+C with curl and with wget: the next start asked the server for the rest (`slow.py`)
- start.sh with stand-ins under bash and dash; packing steps of release.yml run locally, archive unpacked and started

## NOT tested
- **The current source has only passed a syntax check (g++ and mingw), never been linked or run.** The queued builds never got a turn. Build first, then run the start test.
- Unit tests, tiny/run.py, equal greedy ids: not run with these changes. Inference is not touched, but write_pack is (callback only).
- Windows: no build of mine ever finished, neither mingw nor MSVC. start.bat ran only under wine's cmd: starting an existing exe works; Japanese output was garbled and findstr/choice/tar behave differently or are missing there, so real cmd.exe is open. The new test has not run in CI.
- Also open: SmartScreen, the full 27.7GB download and conversion, download of the program from GitHub (there is no release), opening start.sh from a file manager.

## Decisions
- The logic is in the program, not in PowerShell: one implementation, no execution policy, testable in CI.
- Standard model pinned in hub.cpp (repository, commit, sizes, SHA-256 of both files; equal in the hub's API and the repository's SHA256SUMS.txt). Apache-2.0, not gated. Its page calls it a research/red-team release and asks for moderation before any end-user deployment; the program and the guide say so. Mirror: HF_ENDPOINT, which the tests use as well.
- The first of the two files is deleted after conversion, the second stays (n-gram table).
- Folders copied by OneDrive or not writable -> %LOCALAPPDATA%\modelkaizo\models or ~/.local/share/modelkaizo/models.
- The program is unsigned. The guide explains the SmartScreen question and advises against switching protection off. Files fetched by start.bat through curl carry no web mark, so SmartScreen may not ask for that exe: the lead should know this before publishing.
- Statically linked glibc is LGPL: release.yml adds its text, THIRD_PARTY.md explains. The repository itself has no licence; the owner should decide that before the first release.

## Agreed with "model-switch" (a141a87a2c679fd1e, now team "use")
- Models lie in `models` next to the program, else the fallback above; `--models DIR` or `models=DIR` in settings.txt overrides; `model=` is the last model opened. settings.txt is the only settings file.
- easy-start keeps start.bat/start.sh, release, guide, claim_folder, free port, open_browser, utf8_args, settings.txt, hub.*. model-switch does models.{h,cpp}, the page, switching without a restart, starting without a model, downloading from the page with hub.*.
- The console questions stay as the way without a desktop.
- Its commits come on top of ours; it built on 32cec6d, whose start.*/hub.* equal those in the patch. Its changes there: `std::optional<std::string> model_to_start` (nullopt = running already, "" = the page asks, if the new `has_desktop()`); `remember_model(path, folder)` writes `models=` and `model=`, called by main after every load; chats in folder/chats; `place_of(folder, remote)` public; convert() with write_pack(files, out, PackOptions) of "convert"; `serve(chat, models, monitor, port, guided)`. It should adapt the start test for Windows, where has_desktop() is always true. I promised to name the final commits: please do.

## Agreed with "windows" (a29aeb1d6f08ca53b)
It owns run_program and File. Its run_program has the job object, on which `start` relies so that curl ends when the window is closed, and calls cancel() often. Its start_program() sets the console code page, so SetConsoleOutputCP in utf8_args can go when both are merged; utf8() and CMAKE_MSVC_RUNTIME_LIBRARY are the same lines in both.

## Next
1. Build on Linux (-static) and with MSVC in CI; start test on both; unit tests and tiny/run.py.
2. start.bat on real Windows: Japanese text, choice, a path with Japanese letters and spaces, opened inside a ZIP.
3. Three commits, rebase, report. Suggest to the lead: a link in README.md to docs/はじめかた.md and the releases page.
4. Once a release exists: its download through both start files.

Did not work: wine's cmd as a stand-in for cmd.exe; ggml-org/tiny-llamas stories260K (`unsupported model shape`; stories15M-q4_0.gguf of the same repository works).
Helpers in `easy-start/`: win.sh (mingw build), mkwin (exe under wine), slow.py FILE.gguf (hub at 2MB/s on port 18591, for interrupting).
