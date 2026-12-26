# windows: the Windows side of the engine

Aim: review everything inside `#ifdef _WIN32` and the Windows branches of CMakeLists.txt against Microsoft's documentation, fix what is wrong or slow.
Nobody has run the engine on a real PC. CI builds with MSVC (windows-2025), so the code must suit MSVC and mingw. No runs of the big model.

## State
`windows.patch` is against 68898f6 of claude/gifted-cerf-1ux70l. **None of it is tested.** An earlier state compiled with mingw (library and the five
test programs of that time); `modelkaizo.exe` did not link then because my scratch resource-compiler wrapper was broken (the toolchain file here uses windres
directly). After that came the rebase, `Awake` in chat.cpp, the include removals in system_load.cpp and `kOneWay` in open_model.cpp/main.cpp: not compiled at all.
No test has run under Wine, nothing was built on Linux (although async_read.cpp changed for Linux too), nothing was built with MSVC.

## What is in the patch
1. Reads. A Windows handle without FILE_FLAG_OVERLAPPED does one read at a time whichever threads ask, so the 8 (weights) and 32 (attention memory) helper
   threads worked at queue depth 1. Now every handle is overlapped, and AsyncReader uses an I/O completion port instead of helper threads. A read that cannot
   begin is posted to the port as 0 bytes, so that the collector retries it the plain way. In wait(), Windows looks once and then sleeps (a look is a system call).
2. `kOneWay`: the model and `.kv` are opened uncached only on Windows. In Microsoft's published fastfat source an uncached read of a file that also has a cached
   section takes the file exclusively and waits for the reads under way. NTFS is not published; that it does the same is an assumption.
   For this, File reads and writes unaligned pieces of uncached handles by way of whole pages.
3. start_program(): console output in UTF-8 (old code page restored at exit and on Ctrl+C); power throttling (EcoQoS) off, because a program whose window is hidden
   or minimised otherwise counts as unimportant (on battery: efficiency cores, low clock).
4. Awake: no sleep while an answer is written (thread of ChatEngine::work) and while packing.
5. run_program: curl inherits only its two pipe ends (handle list) and sits in a job object, so it ends with the engine.
6. replace_file: rename over an existing file, retried for up to 2 s while a virus scanner or a reader has it open.
7. windows.manifest (UTF-8 code page, long paths; needs Windows 10 1903), static C++ runtime (nothing to install), utf8(path) instead of path.string().
8. Tests: new test_platform; test_async_read with 300 uncached reads at depth 64; run_program tests on Windows too; tiny/run.py in a folder with a Japanese name.

## Reviewed, no change needed
Listens on INADDR_LOOPBACK only: no firewall prompt expected. Sector size: 4096 alignment is enough. curl is started from System32 by full path. More than 64 processors: safe, but only
the cores of one processor group are counted.

## Decided against
Raising the minimum working set or locking memory (takes RAM from other programs, cannot be judged here); large pages (need a privilege ordinary users lack);
SO_EXCLUSIVEADDRUSE (can block an immediate restart); sparse files (a new conversation then takes about 44 instead of 11 MB with Qwen4 on NTFS; effect on asynchronous reads unknown).

## How to test
`apt-get install g++-mingw-w64-x86-64-posix wine64 wine`, then `windows/check.sh REPOSITORY` (written for this handover, never run). Wine does not
prove everything: I did not check whether it enforces the alignment rules of uncached handles or honours the UTF-8 code page of the manifest. Then the usual Linux
tests, test_async_read also with MK_NO_URING=1, and tiny/run.py 1/3 to 3/3. Real proof: the MSVC job of CI, then a PC.

## Measured
Only a stand-in on the Linux machine (`windows/qd.cpp`: the same uncached reads with and without a lock, medians): 8 reads of 512 KB 1.51 ms together, 2.63 ms one
after the other; 32 reads of 4 KB 1.55 and 3.20 ms. This shows what one-at-a-time costs on that disk, not what Windows gains.

## Next steps
1. Compile (mingw, Linux, MSVC), run the tests, fix. 2. Split the wip commits: reads; one way of opening; console, power and sleep; run_program; replace_file; paths, manifest and runtime; tests.
3. README: Windows 10 version 1903 or newer. 4. On a PC: tokens/s with this patch against the old engine; hybrid processors (physical_cores counts efficiency cores too, and a static
split waits for the slowest core); minimum working set.

## Overlap with easy-start
Agreed with its helper: run_program and class File come from this patch; utf8() and the runtime-library line are the same in both; the 127.0.0.1 address line is
its own; start_program() goes before its utf8_args(), whose SetConsoleOutputCP call can then go. Its `start` command relies on the job object and on cancel() being called many times a second while the child is silent; both hold.

## Seen in other parts
chat.cpp renames `state` to `state.prev` and ignores an error; on Windows a scanner can make that fail, and then the state before the question is lost. Harmless as
far as I read it, not tested.
