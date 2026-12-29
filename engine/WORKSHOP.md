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

## The agent (second order of the user, the same night: "add an agent feature, too")
A goal instead of a question: the AI plans, works through the plan by itself with all tools it may use, checks its result, reports. Runs on when the page is closed; can be stopped, paused and steered.

| step | what happens | who decides |
|---|---|---|
| plan | tool `plan(steps)`: 2 to 12 short steps, shown as a list with marks; may be changed later by the same tool | model |
| work | per step rounds of tools (`run_code`, `run_command`, `write_file`, `read_file`, web search, notes); `step_done(number, result)` | model; the host counts rounds and time |
| check | a look with fresh eyes: a new, short context gets only the goal, the files and the outputs and names what is missing or wrong; mended at most twice | host |
| report | what was done, what was not, the files; only what the tools showed | model, its claims compared with the record by the host |

- The host owns the loop: a model that forgets the plan is reminded of the open step, one that repeats a call with the same outcome three times gets another hint and then stops with a report.
- The context does not grow with the work: finished steps are kept as their result (two lines and the names of files), the raw outputs lie in the files of the conversation.
- A message of the user during the work is read at the next round. State is saved sealed with the conversation after each round: after a restart of the program it says 「途中です。続けますか?」.
- What goes out obeys the rules that hold today: only search words that the model made; notes and files never leave the PC.
- One model, one core group: no second model beside it, the memory limit holds.

Permissions (設定 → エージェント): 任せ方 計画を見せてから始める / 全部任せる; 使ってよい道具 仮想PC, ネット検索, ノートを読む, ノートに書く (each on or off); 1回の仕事の上限 30分 (5分 to 8時間), 40手 (10 to 300). What the virtual PC may do stands in its own settings.
Page: a button 「エージェント」 beside 考える; the plan as a list at the top of the answer, the running step open, finished ones folded; 「止める」「一時停止」「続ける」; a sentence and a mark in the list of conversations while it works.
Addresses: `POST /api/send` with `options: {agent: true}` begins one, `{chat, more: true, options: {agent: true}}` goes on with it | `POST /api/agent` {chat, do: "pause"} or {chat, do: "steer", text} | `POST /api/run/allow` {chat, id, yes, always}; id "" and yes false take "always" back.
Lines of the stream: `plan` {steps: [{text, state: "open|now|done|failed", result}]}, `phase` {phase, round, rounds, seconds, limit}, `say` {delta}: what it says between, `steered` {text}, and `run`, `ran`, `outcome`, `ask`, `asked`, `search`, `sources` as in an answer; `text` is the report alone. `done` has more and agent: "ask|paused|stopped|limit|done". In the conversation the reply has `agent`: {state, plan, log: [{step, say, run, search}], rounds, seconds}.
In the code: `code_tools.*` the functions and what is told of a run, `chat_code.cpp` the chat's side of them, `agent.*` the plan and the prompts, `chat_agent.cpp` the loop. Each step starts from the common beginning, the goal, the plan and the results so far, so that the context does not grow.
