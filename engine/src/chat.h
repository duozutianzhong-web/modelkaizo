// Conversations: turns messages into tokens, generates replies, and keeps everything on disk so nothing is read twice.
// Questions are answered one after the other on a thread of their own, whether or not anybody is listening.
// They belong to people, each of whom has a secret. It comes with everything he asks for, is kept only while his question is answered
// or prepared, and is never written down. What is somebody else's does not exist for him.
#pragma once
#include <atomic>
#include <climits>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "request.h"
#include "activity.h"
#include "answer.h"
#include "chat_format.h"
#include "decode.h"
#include "json.h"
#include "model.h"
#include "not_to_eat.h"
#include "notes.h"
#include "places.h"
#include "search_need.h"
#include "turn_log.h"
#include "vault_tools.h"
#include "code_tools.h"
#include "web_search.h"
#include "work_files.h"
#include "workshop.h"
#include "vision.h"

namespace mk {

extern double kFar;  // 25, in the program for tests less
class ChatEngine {
public:
    static const std::vector<Function> kFunctions; static const char* const kUse;  // what the model can do to search the web, and when it is to
    ChatEngine(Model& m, const std::string& dir, WebSearch web = WebSearch(), const std::string& sight = "");  // sight: the file of the encoder for pictures

    Json list(const Secret& who) const;
    Json read(const Secret& who, const std::string& id) const { return read(room(who, id)); }
    // The conversations that contain all of the words: [{id}], and if one is in a message {at: its number, before, hit, after}.
    Json search(const Secret& who, const std::string& words, bool outside = false) const;
    std::vector<std::string> remove(const Secret& who, const std::string& id);  // the notes made in it that could not be taken back
    void rename(const Secret& who, const std::string& id, const std::string& title);
    // What he wants the model to keep to in every conversation.
    std::string rules(const Secret& who) const;
    void set_rules(const Secret& who, const std::string& text);
    // Files that come with questions. add_file: {name, size, text, pages}, or for a picture {name, size, kind: "image", width, height, rgb, view},
    // rgb: its pixels in base64, view: a small JPEG as data URL; returns {id, name, kind, size, tokens} and pages or width and height. A file
    // nobody asks anything about is removed after two days. file: the text, or the view, of one that belongs to conversation `chat`.
    Json add_file(const Secret& who, const Json& request);
    void remove_file(const Secret& who, const std::string& id);
    std::string file(const Secret& who, const std::string& chat, const std::string& id) const { return file(room(who, chat), id); }
    // Has the model look at an attached picture while nobody waits for it, and tells how far it is: {done}, 0 to 1. Who asks no more for ten
    // seconds does not want it any longer. Anybody's question goes first, and what was not finished for it begins again afterwards.
    Json prepare_file(const Secret& who, const std::string& id);
    // Reads the files that a first question will bring while it is still being written, and tells how far that is, as above. chat: the number the
    // conversation will have, files, options: as in ask(), text: anything in the language the question will probably have. The question goes on
    // from there if it begins with just these tokens, otherwise it is read as if nothing had been. This is done for one at a time.
    Json read_early(const Secret& who, const Json& request);
    // Puts a question where its turn will come. chat: the conversation; none, or an unknown one with `new`, begins one. text: the question,
    // files: [id] that come with it; with `again` they replace the last question, or without both that
    // one is answered anew. more: the reply to it, which was stopped and says {more: true}, goes on. key: a request with the same key as the
    // last one is that request, sent once more because the reply was lost; then the result is what live() returns.
    std::shared_ptr<Answer> ask(const Secret& who, const Json& request);
    std::shared_ptr<Answer> live(const Secret& who, const std::string& id) const;  // what is being written or waits in this conversation, if anything
    // The small PC in which the AI runs code; none: it cannot. `use` of its rules is kept to here: with Ask, the answer sends {type: "ask", id, tool, files: [path], text}
    // and waits until allow() was called with that id, and tells {type: "asked", id, yes}. In options, far: the question came through the relay.
    std::unique_ptr<Workshop> pc;
    void allow(const Secret& who, const std::string& chat, const std::string& id, bool yes, bool always = false);  // throws "no such question" if nothing waits for it. always: from now on in this conversation; no id and no: not any more
    WorkFiles files(const Secret& who, const std::string& chat) const;  // throws "no such conversation"
    // The agent of a conversation: options {agent: true} in ask() begins one, and with {more: true} goes on with it. what: "pause" after the round it is in, or "steer": with
    // `text`, which is read at its next round, also of one that does not work now. Throws, for people. Returns the answer that is being written, if any.
    std::shared_ptr<Answer> agent(const Secret& who, const std::string& chat, const std::string& what, const std::string& text);
    void hurry(const Secret& who, const std::string& id);  // enough thought: the reply is to begin
    void leave_off();  // for good: ends the answer that is being written and withdraws the others; what is asked after that is refused
    void stop(const Secret& who, const std::string& id);  // the answer in this conversation; a question that still waits is withdrawn. No id: what is being written for him.
    void work();                       // answers what is asked, until end() is called
    void end() { std::lock_guard<std::mutex> l(queue_); end_ = look_stop_ = true; if (!reading_early_.empty()) stop_ = m_.halt = true; more_.notify_all(); }  // work() returns when nothing waits any more
    bool idle() const { std::lock_guard<std::mutex> l(queue_); return !preparing_ && !now_ && waiting_.empty() && !storing_; }  // nothing would be lost by an end
    Json status() const;                   // for anybody: whether it is busy
    Json status(const Secret& who) const;  // and which of his conversations are answered or wait
    // Conversations from before they were encrypted lie in the folder itself and belong to nobody. adopt() makes all of them his, one after
    // the other, with the rules and files next to them, and returns how many. What was plain is removed only after the encrypted form has been
    // read back and compared; whenever it is stopped, all of it is there in one form or the other. What fails stays where it is, and one whose name he has given to another gets a new one.
    int adopt(const Secret& who);
    int plain() const;                     // how many there are
    // The way back: all of his conversations with their files, and his rules, as they were before they were encrypted, in `to`, which is new or
    // empty. What lies in `dir` is only read; another program may be using it.
    struct Copied { int chats = 0; std::vector<std::string> unread; };
    static Copied copy_plain(const std::string& dir, const Secret& who, const std::string& to);
    // What the disk holds: {models, chats, again, updates} in bytes, see places::Taken, and with here also {places}. all: not only of him.
    Json taken(const Secret& who, bool all, bool here) const;
    bool lighten(const Secret& who, bool all);  // removes `again` as soon as nothing is being asked; false: that is not so yet
    std::function<void(int tokens, double seconds)> answered;                // after each answer, on the thread that answers, as is
    std::function<void()> starts; std::function<void(bool whole)> ends;      // of every answer, on the same thread; whole: it was neither stopped nor broken off
    std::function<void(int tokens, double seconds)> has_read;                // and after each text read for one
    std::function<std::string(const std::string& why)> card_failed;          // the graphics card does not compute any more; returns what to say, nothing if the program starts anew without it. Both are set before work()
    void use_threads(int most) { std::lock_guard<std::mutex> l(queue_); threads_ = most; more_.notify_one(); }  // for the model, from the next answer on
    const Activity& activity() const { return doing_; }
    double clean_every = places::day(), rest = 60, patience = 15;  // patience: seconds that a question waits while the model learns when to search. rest: seconds after an answer until what is worth keeping of the conversation goes into the notes, see keeper.h
    void open_notes(const Secret& own) { notes = std::make_unique<Notes>(home(Owner(own)), own, [this] { return doing_.what != Activity::IDLE; }); vault = std::make_unique<VaultTools>(*notes, home(Owner(own)), own); }
    std::unique_ptr<Notes> notes;  // of the person whose PC this is; none if nobody is at home here
    std::unique_ptr<VaultTools> vault;  // and what changes them
    // A conversation in which notes were read has {notes: "read"}; one in which they were only changed, "changed". From then on the words for the web are written where nothing of them is known,
    // see words_without_notes(). And notes stay on this PC: private_to_pc() tells whether a conversation has them, or may get them from the
    // answer that is being written.
    // A picture or a PDF of the vault that the answer being written waits for, see note_files.cpp. id: as its event {type: "file"} says; any other is unknown.
    std::string wanted_file(const std::string& id);        // where it lies
    void file_came(const std::string& id, Json made);      // what the page made of it: {text}, a picture as for add_file, or {error}
    void saved(const Secret& who, const std::string& id, const std::string& file);  // this conversation, or a part of it, is a note now
    bool private_to_pc(const Secret& who, const std::string& id) const;
    struct Call : ChatFormat::Call { std::string goal, page; std::vector<std::string> queries; std::string of; std::vector<std::string> about; };  // of: the one of several persons or things that this search is for; about: all of them
    static std::vector<Call> calls(const ChatFormat& f, const std::string& said);  // what the model asks for
    // Leaves only words that the model has made: nothing that contains one of the texts the user has written, or a long piece of one, nor
    // `begun` alone, the date which a search is made to begin with. A text of one word may be part of more: without it nothing can be found.
    static std::string stands_in_notes(const std::string& answer, const std::string& found);  // puts right an answer that says of a word that no note has it, though it stands in what the notes gave for this answer
    static std::string not_searched(const std::string& answer, const std::string& went, const std::string& stayed, bool reached = false);  // puts right an answer that tells of a search that was not made. reached: the web was asked for something
    static void own_words(std::vector<Call>& c, const std::vector<std::string>& written, const std::string& begun, const std::vector<std::string>& of_files = {}, const std::function<bool(const std::string&)>& stays = nullptr);  // of_files: numbers and addresses in them

private:
    using Emit = std::function<void(const Json&)>;
    struct Room { std::string dir; Vault vault; };  // where a conversation lies, and what opens it
    std::atomic<bool> left_{false}; void no_model() const;  // throws if nothing can be asked: there is none, or the program is about to start again
    std::string home(const Owner& who) const { return dir_ + "/" + who.id; }
    Room room(const Owner& who, const std::string& id) const;
    Room lobby(const Owner& who) const { return {home(who), Vault(who.secret, "")}; }  // what is his but in no conversation: rules, and files no question has taken along yet
    static std::string file_path(const Room& r, const std::string& id);
    std::string file(const Room& r, const std::string& id) const;
    std::string words(const Room& r, const Json& question) const;  // what the model reads of it
    bool can_see(const Room& r, const Json& file) const;
    Json take_file(const Room& r, const Json& request) const;  // of add_file
    // Files of the vault that go with notes. Pictures are kept with the conversation, as {files} of the step that brought them; of a PDF only what the result says of it.
    bool shows() const;                                // a result can hold a picture
    std::vector<Notes::File> files_for(const Call& c, const std::string& question, const Notes::Found& f, bool aside, std::string& names);
    std::string read_files(std::vector<Notes::File> files, const std::string& about, const Json& msgs, std::vector<WebSource>& to, std::vector<WebSource>& pictures, const Emit& emit);
    bool seen_before(const Room& r, const Json& msgs, const Notes::File& f) const;
    Json fetch_file(Notes::File& f, const Emit& emit);
    std::string result_of(const Room& r, const Json& step) const;
    std::vector<Json> brought_; size_t given_ = 0; bool nobody_ = false;  // pictures of this answer, and how many of them are in its steps; no page has come for a file
    std::mutex file_m_; std::condition_variable file_came_; std::string file_id_; Notes::File file_; Json file_made_; bool file_taken_ = false;  // file_m_ guards the rest. file_id_: empty when nothing is waited for
    ChatWriter::Picture place(const Json& file) const;  // of a picture that can be seen
    Json read(const Room& r) const;
    void look_ahead(std::unique_lock<std::mutex>& l);  // at the first of wishes_; l: of queue_
    void lapse();                                      // forgets what nobody asks for any more; queue_ is held, as for the next two
    bool wished() const;
    bool wanted() const;                               // whether there is something to read early
    void read_ahead(std::unique_lock<std::mutex>& l);  // what early_ says
    struct Early; bool read_on(const Early& e, const Room& here, const Room& front, const ChatWriter& w, const std::vector<int>& t, const std::string& rules, std::unique_lock<std::mutex>& l);
    void keep_notes(std::unique_lock<std::mutex>& l);  // what is worth it of the conversation in memory; stops at once when somebody asks
    std::string proposed(const Room& r, const std::string& request, const Sampling& sure, bool anew = false, const std::string& begin = "", int most = 400); Sampling sure(const std::string& by, const std::string& known) const; bool renew(const Room& r, Json& msgs), learn(const Room& r, Json& msgs, const std::string& today);  // false: it was stopped  // what the model says to that behind the conversation, which stays as it is; empty: it was stopped
    bool begins(const ChatWriter& w) const;            // whether what was read early is how w begins
    ChatWriter first(const std::string& text, int effort, const std::string& told, const std::vector<Function>& known) const;  // a conversation up to the end of its first question
    bool load_seen(const Room& r, const std::string& id, uint64_t key, Sight& v) const;
    void save_seen(const Room& r, const std::string& id, uint64_t key, const Sight& v) const;
    Sight look(const Room& r, const std::string& id, const Vision::Watch& watch) const;  // only on the working thread
    void move_file(const Room& from, const Room& to, const std::string& id) const;  // with what the model has seen of it
    void move_seen(const Room& from, const Room& to, const std::string& id) const;
    std::string read_text(const Room& r) const;  // chat.json as it is
    std::vector<std::string> take_back(const Owner& who, const std::string& id, const Json* chat, size_t to);  // what was written into the notes in this conversation, except for its own note and its messages before `to`. No chat: it is deleted, and what the person had asked for stays
    void write_notes(const Room& r, const struct Talk* said);  // the note of a conversation as it is now, and what the model has just said of it
    void discard(const std::string& path) const;
    void adopt(const Owner& who, const std::string& id);
    std::vector<std::string> lighten_; int lightened_ = 0, to_lighten_ = 0;  // whose; none: everybody's
    void clean(bool alone);                            // removes what nothing needs any more, see places.h
    void daily() { if (!*claim_) { claim_.reset(); claim_ = std::make_unique<Claim>(dir_); } if (*claim_) clean(false); else cleaned_ = now_s(); }
    std::vector<int> kinds() const;  // of beginnings: what can be switched on together, of WEB and NOTES, or what a story is asked for with
    std::string start_name(const std::vector<int>& known, const Room& kept) const;
    Room his_starts(const Owner& who) const { return {home(who), Vault(who.secret, ".start")}; }
    void clear_starts(const Room& kept, const std::string& rules);  // whoever holds queue_, or the working thread
    void settle(const std::string& home) const;  // finishes what a stop of adopt() has left; whoever holds queue_, or is alone
    std::shared_ptr<Answer> find(const Owner& who, const std::string& id) const;
    void line_up() const;                                // tells the questions that wait how many are before them
    void prepare();                                      // reads ahead of time what conversations with web search begin with
    Json answer(Answer& a);                              // returns the last event
    bool keep(const Answer& a, Json& chat) const;        // false: the conversation has been deleted meanwhile
    void close();
    // What lies on disk of a conversation, in its own folder: chat.json (the text), tokens (exactly what the model has read and
    // written), and state-N with the memory files: what the model remembered after N tokens. The states only save time: the rest
    // of the tokens, or all of them, can be read again. The first two are always complete, whenever the program is stopped.
    static std::vector<int64_t> saved(const std::string& path);  // the N of its states, longest first; what a stop left unfinished is removed
    static void forget(const std::string& path);                 // all states
    bool known(const std::vector<int>& tokens) const;  // whether the model has them all
    void convert(const Room& r, const Json& messages);
    void open(const Room& r, const Json& messages);
    void store(bool whole = false);  // whole: even if little would have to be read again
    void hold();  // in the middle of an answer: what is known now, if it took long to read
    std::vector<int> rest_of(const Room& r, Json& messages, size_t step, const std::vector<int>& before) const;
    bool reopen(bool in_thought);  // takes back the end of the last reply; false: nothing would be left to run
    void render(ChatWriter& w, const Room& r, const Json& messages, size_t from, bool think, const std::string& told = "", const std::vector<Function>& known = {}) const;  // told, known: what goes with the first question
    std::string recall(const std::string& text, Json& shown);
    ChatFormat::Call first_call(const std::string& said) const;
    // Does what the model asked for and returns what it gets to read. Found pages are added to `sources`.
    // web, own: whether it may search the web and read notes; with the former, `read` is what it has read of notes before. guard: as {notes} above.
    struct Reach { bool web, own; std::string& guard; const std::vector<std::string>& read; std::string shut; bool aside = false, story = false; };  // shut: why not the web; aside: the notes are asked before it
    std::string look_up(std::vector<Call> c, const std::string& question, const Json& msgs, const Json& steps, Json& sources, int refused, const std::vector<std::string>& of_files, const Reach& may, const Emit& emit);  // refused: how often it had to write other words for this question
    bool note_matters(const std::string& question);  // one says something the answer has to know, though the question does not ask for it
    std::string must_not_eat(const std::string& question, const Json& msgs, Json& sources, const Emit& emit);  // from the notes, if it matters for a question about food
    bool words_without_notes(std::vector<Call>& c, const std::string& question, const Json& msgs, const Json& searches, const std::string& turned_down, const std::string& open);  // msgs: with the question; searches: of this answer. true: all it would look for was looked for already
    std::string about_him(const std::string& question);  // from the notes, as the model reads it, or nothing
    std::string look_in_notes(const Call& c, const std::string& question, const Json& msgs, Json& sources, const std::string& shown, const Reach& may, const Emit& emit);
    std::string work_on_notes(const Call& c, const Json& msgs, const Json& sources, std::string& guard, const Emit& emit);
    bool asked_for(const std::string& wish);  // whether the user has: VaultTools::wish()
    CodeTools code_tools(const Answer& a, const Room& here, std::vector<Copies::File> brought, int shown, const Emit& emit, std::function<bool()> read_notes, bool bounded = true);  // read_notes: whether the user's notes were read in this conversation: then nothing that runs reaches the network; bounded: to a few runs, as in an answer; brought: the files of the questions, which lie in the PC, too
    struct Spoken { std::string think, text, tail, vain; ChatFormat::Pieces call; bool natural = false, over = false; int made = 0, read = 0; double seconds = 0, read_s = 0; };
    bool names_next(const std::string& asked, int number, const std::string& name) const;
    Spoken speak(const std::vector<int>& t, bool think, const std::vector<Function>& known, const ChatFormat::Pieces& begin, const Json& options, const char* as, int number, const Emit& emit, const std::function<bool(const std::string&)>& enough = {}, const std::function<std::string(const std::string&)>& vain = {}, const std::string& barred = {});  // see chat_agent.cpp. barred: the function that is not called now. enough: asked at the end of each line
    Json work_as_agent(Answer& a);
    std::string agent_looks(class AgentWork& w, std::vector<Call> c, const Json& msgs, const std::vector<Copies::File>& brought, int may, bool write, const Emit& emit);  // what the agent looks up on the web and in the notes, under the rules of an answer
    std::optional<bool> may_run(const Answer& a, const std::string& tool, const Json& what, bool allowed, const Emit& emit);  // asks him; allowed: for this conversation, as it was when the answer began
    void learn_need(int may);  // WEB, NOTES
    void run(const std::vector<int>& t, float* logits, const Emit& emit, int most = INT_MAX);  // most: tokens at once
    void read_tokens(const std::vector<int>& t, float* logits, const Emit& emit, int most);
    SearchNeed::Along along_;  // asked with the last tokens that read_tokens() reads
    // What the model remembers can have been damaged on disk. Then it reads the whole conversation, t, once more: who waits for an answer only waits longer.
    // To be called where e is caught; throws it again if that has been done already for this answer, or cannot help.
    Json without_card(const Answer& a);
    void read_again(const Spoiled& e, const std::vector<int>& t, float* logits, const Emit& emit, int most = INT_MAX);
    // What every new conversation with web search begins with, up to the date. It is read once and then kept on disk.
    enum : int { WEB = 1, NOTES = 2, READ = 4, STORY = 8, CODE = 16 };  // which functions it may call; READ: of those of the notes only what finds and opens them; STORY: of beginnings only, a story is asked for; CODE: the small PC
    static const std::vector<Function>& functions(int which);
    std::vector<int> beginning(int effort, const std::string& rules, int which = WEB) const;
    std::string opening(const std::tm& day, int which = WEB) const;
    bool codes(const Json& options) const;  // there is a small PC, and the model may use it
    int wishes(const Json& options, const Owner& who) const;  // what the user has switched on, and what there is
    // Puts the empty conversation behind `known`, which must have been taken from beginning(). kept: where it lies; without rules in it, it is nobody's.
    void begin(const std::vector<int>& known, const Room& kept);
    void begin_known(std::vector<int>& t, const Owner& who, const std::string& rules);  // does so if the tokens t of an empty conversation begin like that, and leaves the rest of them
    void write_file(const Room& r, const std::string& name, std::string_view data, std::string_view more = {}) const;  // complete or not at all; more: what follows data

    Model& m_;
    Activity doing_;
    std::string dir_; places::Bin bin_; std::unique_ptr<Claim> claim_; double cleaned_ = 0;  // claim_: false if another program is at work in dir_
    mutable std::mutex queue_, files_, adopting_;  // files_: held for a moment while chat.json is read or replaced
    std::condition_variable more_, stored_; bool end_ = false;
    std::shared_ptr<Answer> now_;       // this and the next two are guarded by queue_
    std::deque<std::shared_ptr<Answer>> waiting_;
    bool preparing_ = true, storing_ = false, card_told_ = false; int threads_ = 0;  // threads_: to be used from now on; 0: no change
    Listed about_;  // the persons or things the present question is about, as the model named them
    std::map<std::string, std::vector<WebSource>> fetched_;  // in this answer, for each of several: more than there was room to show
    NotToEat eat_; std::string opening_;  // for this answer: what it must not offer, and its first sentences, which the program writes
    std::string went_, stayed_;  // the same of the whole answer
    std::string sent_, held_;  // of the latest look-up: the words that went out, and those that only the notes say and that were taken out
    bool reached_ = false; std::string unreached_;  // whether a search of this answer had a reply, though perhaps an empty one, and why the latest had none
    std::map<std::string, std::pair<int, std::string>> asked_;  // of the service in this answer, for each of several: how often, and with which words
    std::mutex ask_m_; std::condition_variable asked_now_; std::string ask_id_; std::optional<bool> ask_said_; bool pause_ = false; int at_step_ = 0, steps_ = 0; std::map<std::string, std::vector<std::string>> steer_; // the run that waits for his yes; what the agent is told while it works, by conversation
    std::atomic<bool> stop_{false}, hurry_{false}, waited_{false};  // waited_: for the search service
    // What is done early belongs to one person: his files and folders tell whose it is.
    struct Wish { Room front; std::string id, file; double at; bool failed = false; };
    std::vector<Wish> wishes_;          // attached pictures to look at, with the last time somebody asked; this and the next ones are guarded by queue_
    std::string looking_; Room looking_in_;  // the file it is looking at, and the conversation whose waiting question has it
    double looked_ = 0; bool look_stop_ = false, deleted_ = false;  // deleted_: the conversation in memory, while it was looking for another one
    struct Early { std::optional<Owner> who; std::string dir, what; Json question, options; double came = 0, at = 0, done = 0; bool failed = false, typed = false; };
    Early early_;                       // what to read before it is asked, if anything; who: only as long as he asks, dir: of the conversation, what: all of it as text, came: when he asked first, at: last, typed: with a long text in the input field, which is forgotten as soon as nobody asks
    struct Window { std::string key; double came, at; }; std::vector<Window> windows_;  // those that asked for it lately: conversation and files, when they came and when they asked last
    double learn_at_ = 0;               // when to go on with that if nobody asks
    double keep_at_ = 0;                // when the conversations of keep_ will have rested for long enough; 0: nothing is to be kept
    std::vector<Room> keep_;            // those of which the model has not yet said what is worth keeping, the last one at the end
    std::string reading_early_;         // the folder of the conversation this is being done for right now
    // The conversation in memory. It belongs to the working thread as long as that is preparing, answering or storing, then to who holds queue_.
    Room open_;
    std::unique_ptr<State> st_;
    bool unasked_ = false; std::vector<ChatWriter::Picture> shown_; Room shown_in_;  // st_ holds only what was read early, the pictures of that, and where they are
    std::vector<int> pending_;  // tokens that belong to the conversation but have not been run yet
    TurnLog log_;
    int64_t logged_ = 0, before_ = 0, kept_ = 0;  // in tokens: the length in log_, where its latest turn begins, and up to where nothing has to be read again
    bool again_ = false; std::string begun_;     // whether read_again() has been needed; where the beginning of the conversation was taken from
    int64_t chosen_ = 0; int unread_ = 0;         // State::choices() of the latest saved state; the last tokens in log_, which are read together with the next question
    int effort_ = -1;
    int told_ = 0;              // the day on which the model was told how to look things up; 0: not at all
    int able_ = 0;              // where: WEB, NOTES
    int rules_ = 0, rules_at_ = 0;  // which rules it was told, and at which token; 0: none
    WebSearch web_;
    std::unique_ptr<SearchNeed> need_, own_, order_, matters_;
    double reading_ = 60;       // tokens read per second
    double seeing_ = 0;         // seconds that the pictures took in the latest run()
    int64_t seen_ = 0;          // how many there were
    struct Reminder { int from, to, at; };  // tokens [from, to) were repeated at `at`
    std::vector<Reminder> reminders_;
    std::unique_ptr<Vision> eyes_;                  // turns pictures into what the model can read; may be missing
    uint64_t eyes_mark_ = 0;                        // which file it is
    std::deque<ChatWriter::Picture> unseen_;        // pictures among the tokens that have not been run yet
    std::vector<ChatWriter::Picture> read_;         // those of the pictures in st_, in the same order
    void seen() { if (sights_.empty()) m_.look(false); }
    std::deque<Sight> sights_;                      // what the model is about to read of them: of the pictures in st_ that still have a `v`, in this order
    bool see(const std::vector<int>& t, int from, int n, const Emit& emit);  // prepares the pictures that begin among these tokens; false: stopped
    size_t covered_ = 0;        // messages contained in st_ + pending_
    ChatFormat fmt_;
    std::vector<int> stops_, wrote_, next_, cited_;  // of the agent: the latest tokens, what it reads next, and the numbers of its sources
   
};

// For `selftest`: whether what a model saves stays with the person it belongs to; people: whole conversations too, on disk and in use, and what comes of plain and damaged ones.
void check_privacy(Model& m, const std::string& dir, const std::vector<int>& ids, bool people, const std::function<void(const char*, bool)>& check);

}  // namespace mk
