# The workshop: a very small virtual PC inside the program

What the user asked for (30 Dec 2026): a real virtual PC, not only the browser's sandbox, very small and with the least it needs, which the AI
can use freely to check code, with permission settings and fuller coding features. Urgent.

## What it is
A complete computer of its own: processor, memory, disk, network card and a Linux. Written by us like the engine, no hypervisor, no
administrator rights, no Windows feature to switch on; the same on Windows and Linux.

    page  ->  chat (tools of the AI)  ->  workshop.h  ->  child process "modelkaizo machine"  ->  guest (Linux, agent as init)

| part | files | what |
|---|---|---|
| machine | `engine/src/machine/*` | RV64GC (IMAFDC, Zicsr, Zifencei), M/S/U, Sv39, SBI answered by the host (BASE, TIME, IPI, RFENCE, HSM, SRST, DBCN), PLIC, virtio-mmio: block, console with ports, net, rng. Addresses and device tree as QEMU `virt`, so that kernel and guest run in both. First an interpreter with decoded blocks, then blocks translated to x86-64 |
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

## Protocol (virtio-console port `modelkaizo`), frames: 1 byte kind, 4 bytes length (LE), body
host to guest: `F` path 0 data | `R` JSON {command, seconds, memory} | `I` input | `C` end of input | `K` stop | `T` rows, columns (terminal) | `P` list the files
guest to host: `H` hello, version | `O` output | `E` errors | `M` path 0 data (a file that is new or changed) | `D` JSON {code, signal, late, seconds}

## Addresses of the program
`GET /api/workshop` state, permissions, sizes | `POST /api/workshop` permissions, make, add, reset, remove (not through the relay)
`POST /api/run` {chat, files, command, input} answers a stream of lines {"o":..} {"e":..} {"file":..} {"done":..} | `POST /api/run/input`, `/api/run/stop`
`GET /api/chats/ID/work` the files of a conversation | `PUT`, `DELETE /api/chats/ID/work/PATH`

## The tools of the AI
`run_code(language, code, input)`, `write_file(path, text)`, `read_file(path)`, `run_command(command)`. A question for code: write it, run it with small tests of its own, read
the error, mend, at most five rounds; then the answer with the code that ran. Output that goes back to the model is cut in the middle (first 2,000 and last 2,000 signs).

## Kernel and licences
The kernel (GPL-2.0) goes into the packages of the program; the release carries the sources belonging to it (tarball of kernel.org, our config and script). Alpine comes from Alpine, to the user directly.

## What the page expects
As settled between the page (`web/index.html`) and the server; `engine/tests/page/workshop.js` answers in exactly this form. Texts under `why`, `what`, `now` and `error` are shown to the user as they are: plain Japanese.

**State, in `GET /api/status`**, for every page, also through the relay. Without the key `workshop` the page shows nothing of all this.

    "workshop": {"made": true, "have": ["cpp"],              // it can be used; ids of the parts that are there
                 "own": true, "job": {...}, "why": "..."}     // these three only for the page on the PC itself (as "limits")
    job, only while something is being made: {"done": 0.43, "now": "部品をダウンロードしています"}; why: only when it is broken

**Settings, `GET /api/workshop`** (403 through the relay): `Workshop::told()`, that is `{is, what, done, disk, parts: [{id, title, about, bytes, there}], rules: {use, net, hosts, folder, at, memory, seconds}}`, and `"agent"`, its permissions. `POST /api/workshop` with one of `{"rules": {any part of them}}`, `{"make": true}`, `{"add": "cpp"}`, `{"reset": true}`, `{"remove": true}`, `{"agent": {any part}}` answers at once with the same as `GET`; a refusal is a status of 400 with `{"error": "..."}`. `folder` is sent together with `at`. Titles, words and sizes of the parts are taken from here; the page itself knows only `cpp` (without it C++ is not run), `node` (JavaScript goes to node instead of qjs) and `science` (named when numpy or matplotlib is missing).

**A run, `POST /api/run`** (also through the relay, there without network and folder)

    {"chat": ID, "run": "a number made by the page", "language": "python|javascript|c|cpp|shell", "files": [{"path": "main.py", "text": "..."}], "command": "python3 main.py", "input": ""}

The files of the conversation are there as well; those sent along are for this run only and are not kept. Whoever would rather choose the command by `language` may. `input` is what comes first on the standard input, which stays open. The answer: one JSON on each line, sent at once, nothing held back (programs must not collect their output: `PYTHONUNBUFFERED=1` and the like).

    {"step": "waiting" | "starting" | "running"}             // another run is before it, the machine starts, the program runs
    {"o": "text"} {"e": "text"}                              // output, errors; whole UTF-8 signs. No echo of what was typed: the page writes that itself
    {"asks": true} {"asks": false}                           // the program waits for input or not any more. If this never comes, the page shows the field when the code reads input and nothing has come for 0.7 s
    {"file": {"path": "graph.png", "size": BYTES}}           // new or changed, already kept with the conversation: the page fetches it from /api/chats/ID/work/PATH
    {"done": {"code": 0, "seconds": 0.4, "late": false, "stopped": false, "cut": false, "why": ""}}   // as Workshop::Outcome; code -1 with why: it never ran. The files may stand here instead, as "made": [PATH]

A refusal before it begins: a status of 400 or 409 with `{"error": "..."}`. When the connection of a run ends, the run is to be stopped: nobody sees it any more. `POST /api/run/input` `{"chat", "run", "text": "花子\n"}` or `{"chat", "run", "end": true}` (end of the input); `POST /api/run/stop` `{"chat", "run"}`: then `done` with `stopped`.

**The files of a conversation**, also through the relay (PATH: each part percent-encoded; bodies are JSON, as the relay carries only text)

    GET    /api/chats/ID/work        {"files": [{"path": "main.py", "size": BYTES}]}       // asked when a conversation is opened and after each change; an empty list if there are none
    GET    /api/chats/ID/work/PATH   the bytes; 404 if it is gone
    PUT    /api/chats/ID/work/PATH   {"text": "..."} or {"data": BASE64}: written anew; {"from": "old/path"}: that file gets this name, at one stroke. Up to 16 MB, so up to 22 MB of JSON
    DELETE /api/chats/ID/work/PATH

Each answers `{}`, or 400 with `{"error": "..."}` (a name that is none, too large, no room). A file that is run lies there already: `/api/run` then comes with `files: []` and the command, `python3 'src/a b.py'`.

**The terminal** is `/api/run` once for each line, with `language: "shell"`, `files: []`. The command is three lines: `trap 'printf "\036%s\036" "$PWD"' EXIT`, then `cd '/work/DIR' 2>/dev/null || cd /work` where it was in a folder, then what was typed. The page takes the folder between the two signs 036 out of the output and goes on there; so these signs have to come through, and variables do not last from line to line.

**The steps of the AI**, events in the stream of an answer (`/api/send`, `/live`); whoever listens later gets them again:

    {type: "ask", id, tool, files: [PATH], text}  {type: "asked", id, yes}        // a card asks; POST /api/run/allow {chat, id, yes}
    {type: "run", n, tool, language, path, text}                                  // it begins; n: which one it is in this answer. text: the code, the command, what is written
    {type: "ran", n, delta, error}                                                // output as it comes
    {type: "outcome", n, code, late, stopped, cut, seconds, why, made: [PATH], gone: [PATH]}

Afterwards the same stands in the message as `steps[k].run = [{tool, language, path, text, out, err, code, late, stopped, cut, seconds, why, made, gone}]`. 「この会話ではずっと実行する」 sends `{chat, id, yes: true, always: true}`; the server remembers it for the conversation. `{chat, id: "", yes: false}` takes it back (the page offers that in the settings and above the files).

**The agent.** The button 「エージェント」 shows wherever `/api/status` has `workshop`; it holds for one question. As settled with the chat's team:

    begins:   POST /api/send with options.agent = true
    goes on:  POST /api/send {chat, more: true, options: {agent: true}}, after a pause, a stop, a limit, a restart, or with the yes to its plan
    meanwhile: POST /api/agent {chat, do: "pause"} or {chat, do: "steer", text}; "steer" also while it stands still: the page sends the text first and then lets it go on. /api/stop as ever
    {type: "plan", steps: [{text, state: "open|now|done|failed", result}]}          // the whole list, each time it changes
    {type: "phase", phase: "plan|work|check|report", round, rounds, seconds, limit}  // at each round; seconds: how long it has worked, limit: how long it may, in seconds
    {type: "say", delta}                                                             // between the tools; stands under the step that is "now"
    {type: "steered", text}                                                          // it has read what the user said
    run, ran, outcome, ask, asked, search, sources as above; "text" is the report only
    {type: "done", more: true, agent: "ask|paused|stopped|limit"}, or agent: "done"
    in the conversation: agent: {state: "plan|ask|work|check|report|paused|stopped|limit|done", plan: [as above], log: [{step, say, run: {..}, search}], rounds, seconds}, text = the report

What the page takes for granted beyond that: `step` in `log` counts from 1, 0 or nothing means none of them (「そのほかの作業」). What is said and run stands under the step that is "now", unless the line carries `step`. One that goes on tells only what is new, and its `n` of `run` counts on behind those in `log`; the page keeps what it knew. Who opens the conversation while it goes on does not have that: for him the first `plan` line should bring along what was there when it went on, `log`, `sources`, `searches` as in the conversation. Without them the earlier work is missing there until the conversation is opened again after the end. `steered` need not come for what was told while it stood still. `search` in `log` is a list of texts, and may be empty.
Wished for, and left out where it is not there: `/api/status` `"agent": {"chat": ID, "step": 2, "steps": 5}` while one works, for the sentence in the list of conversations; in `/api/chats` `agent: "ask|paused|stopped|limit"` for those that can go on (mark 「途中」).
Settings: `"agent"` of `/api/workshop` is `{start: "show|go", tools: {pc, web, notes, write}, minutes: 5..480, rounds: 10..300}`.

**The preview of HTML** needs nothing from the server. It is an `<iframe sandbox="allow-scripts" srcdoc>`: no origin, no cookies, no secret. Its own policy (`default-src 'none'`, scripts and styles only from the code itself) keeps it from every address, and the page's `<meta>` policy `frame-src 'none'` keeps it from going to one; `srcdoc` is not subject to that. If the server ever sends a Content-Security-Policy with the page, as the relay does, it must allow `script-src 'unsafe-inline'` and `img-src blob: data:`, as `srcdoc` inherits it; `'unsafe-eval'` is not needed. `X-Frame-Options: DENY` does not matter for it.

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
Addresses: `POST /api/send` with `agent: true`; the steps come as lines of the answer's stream `{"plan": [..]}`, `{"step": n, "state": "open|done|failed", "result": ..}`, the rounds as those of the tools; `POST /api/agent` {chat, pause | go | steps, minutes}; permissions in `/api/workshop`.
