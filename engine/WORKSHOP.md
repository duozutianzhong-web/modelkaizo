# The workshop: a very small virtual PC inside the program

What the user asked for (30 Dec 2026): a real virtual PC, not only the browser's sandbox, very small and with the least it needs, which the AI
can use freely to check code, with permission settings and fuller coding features. Urgent.

## What it is
A complete computer of its own: processor, memory, disk, network card and a Linux. Written by us like the engine, no hypervisor, no
administrator rights, no Windows feature to switch on; the same on Windows and Linux.

    page  ->  chat (tools of the AI)  ->  workshop.h  ->  child process "modelkaizo machine"  ->  guest (Linux, agent as init)

| part | files | what |
|---|---|---|
| machine | `engine/src/machine/*` | RV64GC (IMAFDC, Zicsr, Zifencei), M/S/U, Sv39, SBI answered by the host (BASE, TIME, IPI, RFENCE, HSM, SRST, DBCN), PLIC, virtio-mmio: block, console with ports, rng. Addresses and device tree as QEMU `virt`, so that kernel and guest run in both. First an interpreter with decoded blocks, then blocks translated to x86-64 |
| kernel, guest | `engine/machine/*` (config, build script, `guest.c`) | a kernel of kernel.org by fixed sha256, tinyconfig and only what is needed, everything built in; `guest.c`, static, is its init (initramfs) |
| disk | made at the first use | Alpine minirootfs riscv64 by fixed sha256, then `apk add` inside the machine (apk checks the signatures): python3, quickjs, tcc with musl-dev, sqlite, make. As buttons: C++ (g++), Node.js, numpy with matplotlib, git |
| host | `engine/src/workshop.*` | the child process, its limits, the protocol, the permissions, the gateway to the network |
| AI | `chat.cpp` | tools, rounds of correcting |
| page | `web/index.html` | run buttons, files, terminal, settings |

## Rules
1. Isolation: the machine is a child process under a job object (Windows) / its own process group with rlimits (Linux) that can open no file but its kernel, disk and snapshot. A crash there is an error message here, never the end of the program.
2. The limit of the program's memory holds with the machine in it (5 GB stays 5 GB): while the machine runs, the engine gives that much of its cached weights back.
3. Nothing of the user lies unsealed on the disk. The system disk is read only and holds nothing personal; the work folder `/work` lies in the memory of the machine; the files of a conversation are kept sealed with it (`sealed.h`) and put into the machine for a run. The snapshot (state after booting, to start in a fraction of a second) is made before anything of the user comes in.
4. Network: none by default. Allowed hosts go through our gateway (names resolved by the host, TCP only). Addresses of the PC itself and of the home network are never reachable, whatever the setting.
5. The settings cannot be reached through the relay. Runs can, without network and folders.
6. The answer says that code was run only if it was, and with what outcome.
7. Files only in the program's own folder (`places.h`); a button removes the whole workshop.

## Permissions (設定 → 仮想PC)
| setting | choices, the first is the default |
|---|---|
| AIが仮想PCを使う | 自由に使う / 毎回きく / 使わない |
| インターネット | つながない / 決めた相手だけ / つなぐ |
| PCのフォルダ | なし / 選んだフォルダを読むだけ / 選んだフォルダを読み書き |
| メモリ | 256 MB (128 to 1024) |
| 1回の実行時間 | 60秒 (10秒 to 10分) |
| 使うCPU | 1コア |
| 入れるもの | C++, Node.js, 計算とグラフ, git; はじめの状態に戻す, 仮想PCを消す |

## Interface (host side, `workshop.h`)
    struct File { std::string path, data; };                       // path relative to /work, no "..", 16 MB a file, 64 MB in all
    struct Job { std::vector<File> files; std::string command, input; int seconds = 0; };   // command goes to sh -c in /work
    struct Outcome { int code = -1; bool late = false, stopped = false; std::string out, err; std::vector<File> made; double seconds = 0; };
    class Workshop { State state(); Outcome run(const Job&, live, const std::atomic<bool>& stop); void type(std::string_view); ... };

## Protocol (virtio-console port `modelkaizo`)
Frames of 1 byte kind, 4 bytes length (little endian), body: the list is at the top of `engine/machine/guest.c`. One run after the other; after each
all that can be written to is new. There is no network card: the init answers names itself with made-up addresses, takes the connections to them and
passes them on as "name, port" and bytes, so that nothing without a name can be reached and the host takes no packets apart. TCP only, to the ports 80,
443, 22, 9418 and those that the settings name. The machine is told to keep its state by a frame `S`, which it takes itself.

## Addresses of the program
`GET /api/workshop` state, permissions, sizes | `POST /api/workshop` permissions, make, add, reset, remove (not through the relay)
`POST /api/run` {chat, files, command, input} answers a stream of lines {"o":..} {"e":..} {"file":..} {"done":..} | `POST /api/run/input`, `/api/run/stop`
`GET /api/chats/ID/work` the files of a conversation | `PUT`, `DELETE /api/chats/ID/work/PATH`

## The tools of the AI
`run_code(language, code, input)`, `write_file(path, text)`, `read_file(path)`, `run_command(command)`. A question for code: write it, run it with small tests of its own, read
the error, mend, at most five rounds; then the answer with the code that ran. Output that goes back to the model is cut in the middle (first 2,000 and last 2,000 signs).

## Kernel and licences
The kernel (GPL-2.0) goes into the packages of the program; the release carries the sources belonging to it (tarball of kernel.org, our config and script). Alpine comes from Alpine, to the user directly.
