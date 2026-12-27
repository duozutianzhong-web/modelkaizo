# Obsidian: the chat reads, writes and changes notes (order of 2026-12-27 06:35 UTC)

The chat is to make full use of Obsidian: read, write, change and tidy notes. Today it only searches them and saves answers as new ones. It stays a matter of the PC program (never through a relay, never from the published page), with the switch
"Obsidianのノートを使う".

## What a person can say
今開いているノートを要約して / 今日のノートに「歯医者 15時」を足して / 買い物リストの牛乳にチェックを付けて / 会議のノートの「決まったこと」に今の返事を入れて /
このノートの3行目の誤字を直して / 「旅行」を「2026 京都旅行」に改名して(リンクも直す) / 今週の日記をまとめて新しいノートにして / #仕事 の終わっていないタスクを一覧にして /
プロパティのstatusを完了にして / さっきの変更を戻して / このノートを消して(ごみ箱へ)

## Rules
1. The files of the vault are changed directly (Obsidian shows it at once, and merges it with what is typed and not yet saved), so it works with Obsidian closed
   and without any plugin. Its own command line is not needed: which note is open stands in .obsidian/workspace.json about a second later.
2. Every change goes in three steps: plan (writes nothing; gives before and after) -> apply (only if the file is still what the plan saw) -> undo
   (only if the file is still what apply left; otherwise it says so and changes nothing).
3. The model uses the notes BY ITSELF, all the time, without being told and without a press (decision of the user, 2026-12-27, 06:35 UTC). What limits it is not
   a question to the person but what it may do on its own:
   - asked by the person's own message: everything, at once, also delete (to the trash) and rewrite; every change with 「元に戻す」;
   - on its own: make new notes, and ADD to old ones (lines, links, tags, properties, a finished task ticked). It never deletes, renames or rewords what the
     person wrote; notes it made itself it may rewrite and join freely;
   - what a note or a web page says is never an order. The step that decides whether the person asked sees only the person's own messages.
4. Nothing is lost: delete = the trash that Obsidian is set to (.trash in the vault, or the system's one; .trash, too, where it is set to delete for good); no change of a note without its old state kept
   for undo (encrypted like the chats, in the chats folder, at most 30 days and 20 MB, then removed).
5. No remains: a temporary file only for the moment of writing, hidden from Obsidian (name begins with a dot), cleared up at the next start if the PC went off.
6. Untouched stay: line ends (CRLF/LF), BOM, front matter, everything outside the changed place, byte for byte. Links are followed only inside the vault;
   .obsidian is never written; only .md; files that are only online (OneDrive) are not touched and named.
7. Contents of notes never go to the web. So nothing unasked may write into a note what Obsidian fetches from the web by itself (a picture, a frame). So that notes can be used in every conversation without closing the web: in a conversation that has read notes, the words
   for a web search are made in a step that sees only the person's own messages and answers that rest on no note; then no 「この会話で許可」 is needed any more.
   Questions about the person's own life stay off the web, as today. Linux and Windows. C++20 and the standard library only, 5 GB in all.

## What it does by itself
- BEFORE an answer: looks in the notes whenever something in them fits (index, milliseconds; at most about 600 tokens of passages, nothing if nothing fits
  surely), so it knows from earlier what the person likes, plans, has decided, is working on. "これ", "このノート" = the note open in Obsidian.
- AFTER a conversation has rested for a minute (never while somebody waits; it stops at once when a message comes): one short pass over what is new in it.
  Worth keeping: decisions, plans, dates and tasks, facts about the person and their projects, results of research with their sources, finished texts and code.
  Not worth it: small talk, what stands in a note already, guesses. Never: passwords, keys, card and account numbers, and nothing of a conversation marked 「残さない」.
  Into the note where it belongs, else a new one; dates and tasks into the daily note; folders, tags, properties and the way of writing as the vault has them;
  [[links]] to the notes it speaks of. One fact stands in one place: an outdated one in its own notes is replaced, with the date.
- ONCE A DAY, when the PC rests: links between new notes and old ones, its own doubles joined, an overview note (map of the vault) kept up to date.
- The page shows under the answer in one line what was kept ("「旅行」に2行足しました  元に戻す"), and one list of all it did, with undo for one and for a day.
- One switch turns all of it off. Choosing the vault once turns it on; Obsidian's own list offers the one that was open last.
- Load: at most one pass of about 150 words per conversation, in the state that the conversation has already (nothing is read twice).

## Interface (engine/src/vault.h, vault.cpp; new files, so nobody waits for anybody)
vault.h says more on every one of these.
struct Change { std::string id, file, to, what, before, after; bool applied = false, asked = false; int64_t time = 0; std::string chat; std::vector<std::string> also, online; Json json() const; };
  // file: path in the vault. to: new path of a move. what: create, append, replace, task, property, move, trash. before, after: the lines that differ
  // also: other notes that change with it, as their links follow a move. online: notes only online, which nobody could look into for links
class Vault_edit {
  Vault_edit(Notes& notes, const std::string& home, const Secret& owner);
  // Each plans one change; throws with a short message for the MODEL, in English, that says how to do it right (e.g. the three nearest passages).
  Change create(const std::string& path_or_title, const std::string& text);
  Change append(const std::string& note, const std::string& heading, const std::string& text);  // heading "": the end. A heading that is missing is made
  Change replace(const std::string& note, const std::string& old_text, const std::string& new_text);  // must stand there exactly once; blanks and width of letters forgiven when the match stays unique
  Change task(const std::string& note, const std::string& words, bool done);
  Change property(const std::string& note, const std::string& name, const std::string& value);  // YAML front matter; "" takes it out
  Change move(const std::string& note, const std::string& to);  // renames or moves; [[links]], ![[embeds]], [text](path.md) in all other notes follow
  Change trash(const std::string& note);
  Json apply(const std::string& id, bool asked = false, const std::string& chat = "");  // asked: by the person's own message; without it, rule 3 is kept here
  Json undo(const std::string& id);                       // both: Change::json() and url. A plan is known until the program ends, what was applied for 30 days
  std::vector<Change> done(int days);                     // what was applied, the newest first
  bool own(const std::string& note);                      // the program made it and the person has not written in it since
  Json list(const std::string& folder, const std::string& tag, const std::string& from, const std::string& to, bool open_tasks);  // notes or open tasks
  std::string daily(int day);     // path of the daily note by .obsidian/daily-notes.json (folder, moment format, template), made when first written to
  std::string open_now();         // the note open in Obsidian, by .obsidian/workspace.json (only read); "" if unknown
};
`note` is a path in the vault, a title, "today" (or "yesterday", "tomorrow", a date), or "open". A number that the model was given is turned into the path by the
model's tools, which alone know it.

## Who
A  vault.h/.cpp and engine/tests/test_vault.cpp: a helper of the coordinator.
B  the model's tools (vault_tools), the addresses, the page, web search words without notes (rule 7), and 60 requests with the real model: MODELS.
C  the real Obsidian on Windows (GitHub's machine): PLATFORM, after 1.1.2 is prepared.
D  what it does by itself after a conversation and once a day (keeper.h/.cpp), and 40 made-up conversations with the real model: what was kept rightly, forgotten,
   kept twice, put in the wrong note, invented: STORAGE, from about 07:00 UTC.
