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
    struct Job { std::vector<File> files; std::string command, input; int seconds = 0; bool open = false; };   // command goes to sh -c in /work. open: the input goes on after `input`, until end_input()
    struct Outcome { int code = -1; bool late = false, stopped = false; std::string out, err; std::vector<File> made; double seconds = 0; };
    class Workshop { State state(); Outcome run(const Job&, live, const std::atomic<bool>& stop); void type(std::string_view); ... };

## Protocol (virtio-console port `modelkaizo`)
Frames of 1 byte kind, 4 bytes length (little endian), body: the list is at the top of `engine/machine/guest.c`. One run after the other; after each
all that can be written to is new. There is no network card: the init answers names itself with made-up addresses, takes the connections to them and
passes them on as "name, port" and bytes, so that nothing without a name can be reached and the host takes no packets apart. TCP only, to the ports 80,
443, 22, 9418 and those that the settings name. The machine is told to keep its state by a frame `S`, which it takes itself.

## Addresses of the program
Errors are a status of 400, 403 or 404 with `{"error": "..."}`, plain Japanese. "At home": the page on this PC, of the person whose PC it is. Everything else, a relay above all, gets `far`: no network and no folders.

**`GET /api/status`** has for everybody `"workshop": {"made": true, "have": ["cpp"]}`, at home also `"own": true`, `"job": {"id": "base" | an addition | "reset" | "remove", "done": 0.43, "now": "..."}` while something is made, and `"why"` if that failed. Without the key there is no small PC.

**`GET /api/workshop`** (at home only, 403 else): what `Workshop::told()` says, `{is, what, done, disk, parts, rules}`, and `agent: {start: "show" | "go", tools: {pc, web, notes, write}, minutes: 5 to 480, rounds: 10 to 300}` (`agent.h`).
`POST /api/workshop` with any of `{rules: {only what changes}, agent: {the same}, make: true, add: "cpp", cancel: true, reset: true, remove: true}` answers with the same as `GET`. `cancel` ends what is being made: a PC that was there before stays, else nothing is left.

**`POST /api/run`** `{chat, run, command, input, files: [{path, text | base64}], language, code, rows, columns, open}`. `run`: a number made by the page, by which the others below name it. The run gets the files of the conversation; `files` are for this run alone, in the place of those with the same names, and are not kept.
Without `command` it is made from `language` (python, javascript, c, cpp, sh and their other names) and `code`, or the only one of `files`; C++ without its addition is an error that says so. C is translated to a file first: `tcc -run` needs one that Alpine has in another package. `rows` and `columns`: a terminal. The standard input stays open after `input`, unless `open` is false.
The answer, `application/x-ndjson`, one JSON on each line:

    {"step": "waiting"}  {"step": "running"}      another run goes first; it is its turn
    {"o": text}  {"e": text}                      output and errors, only whole letters; what is none is U+FFFD
                                                  at the end also what the small PC itself has to say, such as that the memory was not enough, as an error
    {"file": {"path", "size"}}  {"gone": path}    after its end: new or changed, and kept already; deleted
    {"done": {code, late, stopped, cut, seconds, why, left}}   the last line. left, if there is any: paths that could not be kept, by their name or for want of room
    {}                                            a sign of life after 15 s of silence

A connection that breaks ends the run. `POST /api/run/input` `{chat, run, text}` or `{chat, run, end: true}`, `/api/run/stop` `{chat, run}`, `/api/run/size` `{chat, run, rows, columns}`; without `run` the first of the conversation is meant, for `stop` all of them. What is typed before its turn is kept for it.
`POST /api/run/allow` `{chat, id, yes, always}`: the answer to a question of the AI, 「毎回きく」. `always`: no more questions in this conversation; `id: ""` with `yes: false` takes that back. An unknown `id` is "no such question".

**`GET /api/chats/ID/work`** `{files: [{path, size}], size}`; `GET .../work/PATH` its bytes (each part percent-encoded); `PUT` and `DELETE` answer with the new list. What a `PUT` brings is JSON, since only texts go through a relay: `{text}` or `{data: BASE64}`, what will be in the file, or `{from: PATH}`, which gives this name to the file that has that one now, at one stroke; exactly one of them. With another type of content than `application/json` the body is the file itself. Who cannot read the conversation can do none of it, and a conversation with notes stays at home with its files, too.
They lie in one sealed file, `work`, beside chat.json, so that a change is made at one stroke (`work_files.h`). Names: "/" between the parts, at most 200 bytes, no "..", no signs that nobody sees, nothing that Windows cannot have.

**The agent**: `POST /api/send` with `options: {agent: true}` begins one, with `more: true` besides one goes on that was paused or interrupted. `POST /api/agent` `{chat, do: "pause"}` or `{chat, do: "steer", text}` for one that works: after its round, or read at its next one. All of it by who may ask in that conversation, also from outside.

## The tools of the AI
`run_code(language, code, input)`, `write_file(path, text)`, `read_file(path)`, `run_command(command)`. A question for code: write it, run it with small tests of its own, read
the error, mend, at most five rounds; then the answer with the code that ran. Output that goes back to the model is cut in the middle (first 2,000 and last 2,000 signs).

A run whose program never began (command not found, a wrong path, a slip in the command line) does not count towards the five, three times at most. What a compiler makes (ELF files, `*.o`, `*.pyc`, `__pycache__`) is there for the later runs of the same answer and is not kept with the conversation, since it can be made again, unless the question asks for it (exe, 実行ファイル, バイナリ). Folders that tools make for themselves (venv, node_modules, .git, caches) are not kept, nor more than 200 new files of one run unless the question names such a number; the model is shown 20 names at most, the page 200.

After the answer (`CodeTools::closing()`): code that differs from what ran is run once more, together with the blocks of the same language before it, then alone; only what fails both ways gets a remark, and not for a name that a block before it defines. If the model has written no file itself, the longest program of the answer that ran is kept in the conversation's files by the program, without a token: under the name the answer gives it, else that of its first function or class, else `program`; a file that is there is never replaced (`name2.py`).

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
- What goes out obeys the rules that hold today: only search words that the model made; notes and files never leave the PC, unless the user opens the internet to the small PC: then a program in it can send out what lies in the conversation, and the settings say so. Once the notes were read in a conversation, what the model runs in it has no network, whatever the settings say (`Job::apart`).
- One model, one core group: no second model beside it, the memory limit holds.

Permissions (設定 → エージェント): 任せ方 計画を見せてから始める / 全部任せる; 使ってよい道具 仮想PC, ネット検索, ノートを読む, ノートに書く (each on or off); 1回の仕事の上限 30分 (5分 to 8時間), 40手 (10 to 300). What the virtual PC may do stands in its own settings.
Page: a button 「エージェント」 beside 考える; the plan as a list at the top of the answer, the running step open, finished ones folded; 「止める」「一時停止」「続ける」; a sentence and a mark in the list of conversations while it works.
Addresses: `POST /api/send` with `options: {agent: true}` begins one, `{chat, more: true, options: {agent: true}}` goes on with it | `POST /api/agent` {chat, do: "pause"} or {chat, do: "steer", text} | `POST /api/run/allow` {chat, id, yes, always}; id "" and yes false take "always" back.
Lines of the stream: `plan` {steps: [{text, state: "open|now|done|failed", result}]}, `phase` {phase, round, rounds, seconds, limit}, `say` {delta}: what it says between, `steered` {text}, and `run`, `ran`, `outcome`, `ask`, `asked`, `search`, `sources` as in an answer; `text` is the report alone. `done` has more and agent: "ask|paused|stopped|limit|done". In the conversation the reply has `agent`: {state, plan, log: [{step, say, run, search}], rounds, seconds}.
If the request asks for the web, a step is not closed the first time while nothing was searched, and the report says so if nothing ever was. A program that ended with an error when it was last started is named under a report that speaks of success. The first `plan` line of an answer that goes on also has `log`, `sources` and `searches`. `GET /api/status` has `agent`: {chat, step, steps} while one works, but not through the relay.
While a folder is opened, a question that speaks of files gets the functions, too; write_file and read_file of /folder/... are carried out as a command in the small PC, so that the permission counts. What comes back from `/folder` is only written to the disk if the run was at home and the folder is open for writing. A file that is there is replaced only if it still is exactly what the machine was given; else (its owner has changed it meanwhile, it could not be read, it lies only online) it stays, and the new one goes beside it as `NAME (仮想PC).EXT`. Nothing is ever deleted there. What cannot be read is not given to the machine, and the run says how many files that are.
An answer that claims a run without one is followed by a note, also where the model may not use the small PC.
A question for permission waits 120 s; then the run counts as not allowed (`asked` has nobody: true), and an agent pauses with what it has.
In the code: `code_tools.*` the functions and what is told of a run, `chat_code.cpp` the chat's side of them, `agent.*` the plan and the prompts, `chat_agent.cpp` the loop. Each step starts from the common beginning, the goal, the plan and the results so far, so that the context does not grow.

## What the page expects
State, settings, runs, files: see "Addresses of the program"; `engine/tests/page/workshop.js` answers in that form. Texts under `why`, `what`, `now` and `error` are shown to the user as they are: plain Japanese. Programs must not collect their output: Python is told so by the init of the small PC (`PYTHONUNBUFFERED=1`); a C program that asks something without `fflush` shows its question only at the end, unless it has a terminal (`rows`, `columns`).
Of a run the page would also understand `{"step": "starting"}`, while the machine starts, and `{"asks": true | false}`, when the program waits for input; the server sends neither. So the page shows the field when the code reads input and nothing has come for 0.7 s.

A file that is run lies in the conversation already: `/api/run` then comes with `files: []` and the command, `python3 'src/a b.py'`. The page sends no file of more than 16 MB.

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
