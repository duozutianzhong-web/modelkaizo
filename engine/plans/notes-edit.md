# Obsidian: the chat reads, writes and changes notes (order of 2026-12-27 06:35 UTC)

The chat is to make full use of Obsidian: read, write, change and tidy notes. Today it only searches them and saves answers as new ones. It stays a matter of the PC program (never through a relay, never from the published page), with the switch
"Obsidianのノートを使う".

## What a person can say
今開いているノートを要約して / 今日のノートに「歯医者 15時」を足して / 買い物リストの牛乳にチェックを付けて / 会議のノートの「決まったこと」に今の返事を入れて /
このノートの3行目の誤字を直して / 「旅行」を「2026 京都旅行」に改名して(リンクも直す) / 今週の日記をまとめて新しいノートにして / #仕事 の終わっていないタスクを一覧にして /
プロパティのstatusを完了にして / さっきの変更を戻して / このノートを消して(ごみ箱へ)

## Rules
1. The files of the vault are changed directly (Obsidian sees it by itself), so it works with Obsidian closed and without any plugin. Obsidian's own
   command line (`obsidian`, since 1.12, switched on by the person in its settings) is used in addition where it is there: which note is open.
2. Every change goes in three steps: plan (writes nothing; gives before and after) -> apply (only if the file is still what the plan saw) -> undo
   (only if the file is still what apply left; otherwise it says so and changes nothing).
3. Applied at once with an 「元に戻す」 button if the person's OWN message of this turn asks for the change. In every other case (the model's own idea,
   a wish that stands in a note or on a web page) and always for: delete, more than 3 notes, or a note rewritten by more than half: shown first, done
   only after a press on 「この内容で変更」. What a note or a page says is never an order.
4. Nothing is lost: delete = the vault's trash as Obsidian is set to (.trash in the vault, or the system's one); no change of a note without its old state kept
   for undo (encrypted like the chats, in the chats folder, at most 30 days and 20 MB, then removed).
5. No remains: a temporary file only for the moment of writing, hidden from Obsidian (name begins with a dot), cleared up at the next start if the PC went off.
6. Untouched stay: line ends (CRLF/LF), BOM, front matter, everything outside the changed place, byte for byte. Links are followed only inside the vault;
   .obsidian is never written; only .md; files that are only online (OneDrive) are not touched and named.
7. Contents of notes never go to the web, as today. Linux and Windows. C++20 and the standard library only, 5 GB in all.

## Interface (engine/src/vault.h, vault.cpp; new files, so nobody waits for anybody)
struct Change { std::string id, file, to, what, before, after; bool applied = false, needs_yes = false; };  // file: path in the vault. to: new path of a move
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
  Json apply(const std::string& id); Json undo(const std::string& id);
  Json list(const std::string& folder, const std::string& tag, const std::string& from, const std::string& to, bool open_tasks);  // notes or open tasks
  std::string daily(int day);     // path of the daily note by .obsidian/daily-notes.json (folder, moment format, template), made when first written to
  std::string open_now();         // the note open in Obsidian: by its command line, else by .obsidian/workspace.json (only read); "" if unknown
};
`note` is a path in the vault, a title, a number the model was given, "today", or "open".

## Who
A  vault.h/.cpp and engine/tests/test_vault.cpp: a helper of the coordinator, now.
B  the model's tools (chat.cpp), the addresses, the page (before/after, 「元に戻す」, 「この内容で変更」), and 60 requests with the real model: MODELS, now.
C  the real Obsidian on Windows (GitHub's machine): that it shows our changes at once, its command line, daily notes, trash: PLATFORM, after 1.1.2 is prepared.
