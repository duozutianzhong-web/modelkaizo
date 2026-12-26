# convert: turning a GGUF into the engine's file (`modelkaizo pack`)

## Aim
Space check before starting, progress with remaining time, continuing after being stopped, giving back the source's space only with an explicit option, several threads, split GGUF files, clear messages for damaged / incomplete / unsupported files, checksums. Old .mkp files must stay readable. Layout of experts inside the file belongs to helper "storage". Never write to the folder of the published model; never use the delete option on real GGUF files.

## State: two commits on top of 68898f6 (convert.patch)
1. "Lay out quantised weights several times faster" (qmat.cpp, pack_group). FINISHED, measured once with pg.cpp (min of 7 repetitions, inside lock.sh shared, so not a quiet machine): identical bytes to the old code for all 16 formats on random blocks. MB/s per thread old -> new: IQ3_XXS experts 37 -> 396, IQ3_S experts 38 -> 373, Q4_K 415 -> 4048, Q5_K 135 -> 2548, Q6_K 275 -> 1370, Q3_K 214 -> 1229, IQ4_XS 195 -> 3779, Q8_0 1326 -> 5468; IQ2_XS (627 -> 588) and BF16 (2906 -> 2571) unchanged code, noise. test_kernels NOT yet run on it.
2. "WIP: convert safely..." (pack, gguf, platform, main, README, tests/test_pack.cpp). Compiles (g++, warnings on). NOT TESTED in its present form. Last full test run was on an earlier version: everything passed except two checks of --delete-source-while-converting.

## Read this first: a bug that destroyed data
In that run, conversions that empty their source gave a wrong model. Cause, found by reading: `Packing::uses` joined two ranges of the GGUF if the next tensor began after them, even if the rest of the first tensor was still needed, so that rest was given back before it was converted. Fixed with the set `ends` (join only across padding). The fix has only been compiled. Do not merge before test_pack passes, especially "the same model while its source is emptied" and "continuing changes nothing". The first of the two failures may also have been only the test's demand for more than 2 runs (now more than 1).

## Design and why
- File: page 0 = Head, then table of checksums (XXH64 of every piece), directory, weights. Directory used to be at the end; at the front the file is written in order (Windows would otherwise fill everything before it with zeros). Head begins with the same three fields, directory format unchanged, so old programs should read new files and new ones read old files (Head.size = 0: no checksums). Neither direction has been tried yet: check with same.cpp and bins/k18.
- Plan first, then write: make_plan gives exact offsets and size; `Packing` decides about space and continuing before anything is written; run() writes OUT.part and renames it.
- Pieces of 8MB, each done by one thread: read, lay out, write, read back, compare the checksum. Direct I/O. Every 512MB: sync, checksums, sync, head with `done`. No signal handler needed.
- It continues if names, types, offsets, sizes and times of the source and the directory are the same. Otherwise it starts anew, except when the .part is the only copy (Head.emptied): then it refuses.
- delete_source: head says emptied, the GGUF gets the magic "GG--" so no program takes it for a model, then ranges are given back (fallocate punch hole / FSCTL_SET_ZERO_DATA) only after they are safe in the .part. The file with the n-gram table is kept.
- Errors: ModelError with a kind and numbers (gguf.h). Texts go to PackOptions::say.
- main: OUT may be left out or be a folder; one part of a split file is enough; `modelkaizo check MODEL`.

## Agreed with model-switch (it builds on this)
pack_need(paths, out) -> PackNeed {size, room, lean, free, goes_on, only_copy}; PackOptions::say; ModelError kinds; numbers under general.sampling.* go to reals["sampling.*"]. Their page asks the user separately before delete_source.

## Test
- build/test_pack (also in ctest). Then test_kernels and the other tests of the brief, tiny/run.py, greedy ids old/new at 5GB on avx512 and avx2: all still to do.
- convert/: pg.sh (pack_group old/new; needs the old sources, see its first lines and `git show 68898f6:engine/src/...` into oldsrc/), same.cpp (compares two .mkp apart from positions), time.sh + mid.py (old/new times, not run yet), win.sh + stub.cpp (Windows build with mingw, run with wine; needs a clean environment as in the script or wine aborts), hdr.py (prints GGUF headers). They contain paths of the old machine.
- Wine run of an earlier version: got through converting, continuing and replacing, then stopped at a rename of an open file in the test itself (fixed since). Giving back space on Windows never ran.

## Next steps
1. Run test_pack, fix, then all tests. 2. README: the placeholder @LEAN@ must be replaced: total GB for Qwen4 with the delete option = both GGUF files + "lean" that `pack` prints when refused for lack of space (target folder on the same drive as the GGUF). 3. Compare old and new .mkp of a small model with same.cpp; load a new file with the old binary and an old file with the new one. 4. Times old/new; try more threads than cores, since threads wait for the disk. 5. Try by hand: small tmpfs (no space), kill -9 in the middle, a loop-mounted filesystem without hole punching. 6. Split the WIP commit's message into a proper one; rebase (CMakeLists.txt conflicts where tests are added).

## Not solved
GGUF has no checksums, so a damaged download is only noticed through scales that are not numbers (error) or more than 1MB of zeros (warning). Whether real models trigger the zero warning wrongly has not been checked.

## Seen elsewhere
weight_store.cpp opens the n-gram file through path(...).string(), not fs_path: names that are not ASCII may fail on Windows (not tried).
