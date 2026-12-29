// From an address on the model hub (huggingface.co) to a model that is ready to open. Nothing here prints or asks.
#pragma once
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mk {

struct Stopped : std::runtime_error { using std::runtime_error::runtime_error; };  // meant for the user: what() says all there is to say

struct Remote { std::string path; uint64_t size; std::string sha256;  // empty: the hub does not say
    uint64_t loads = 0; std::string rest = ""; int layer = -1; std::vector<int> ways = {};  // only with a list of our own experts. loads, rest: size and SHA-256 of what is left of the file without the experts that ours replace. layer: whose experts these are. ways: in which of the ways each is stored, numbered by their first expert; empty: all alike
    uint64_t bytes() const { return loads ? loads : size; }
};
struct Source {
    std::string repo, commit, licence; std::vector<Remote> files; uint64_t packed = 0; int table = -1;  // packed: size of the model file, estimated from above; exact if the file is known here that is still needed next to it, the table
    std::string title = "", base = "";  // of such a list: the name of the model, and the address of the folder with the list. The files with experts come last
    Remote eyes = {"", 0, ""};  // the file next to the model with which it sees pictures, not counted in bytes(); size 0: none is known
    Remote guess = {"", 0, ""}; std::string guess_repo = "", guess_commit = "";  // the small model that guesses for this one, from a page of its own; it lies beside it as MODEL.mkp.guess and is not counted either
    uint64_t bytes() const { uint64_t n = 0; for (auto& f : files) n += f.bytes(); return n; }
    std::string name() const;
};
extern Source kQwen4, kQwen8;  // the same model with 2 and with 8 bits. Nothing changes them but the program for tests
std::vector<Source> look_up(std::string address);  // what a page or one file of it offers, smallest first; never empty. An address that ends in .json is that of a list made by make/list.py: a model of which some layers have experts of our own
// What a page of the hub says of a model. All of it is a stranger's text.
struct HubPage {
    std::string repo, commit, licence, family, layout, begins, ends, changed;  // family: the architecture; layout: the chat template; begins, ends: its tokens; changed: a day
    double weights = 0, loads = 0, likes = 0; bool locked = false; std::vector<Source> files = {};  // files: smallest first, only whole models that can be checked; none in a list
    std::string title() const;
    std::string maker() const { return repo.substr(0, repo.find('/')); }
    bool known() const;  // whether the engine computes this family
};
HubPage page_of(const std::string& address);                  // like look_up(), but also what cannot be used
std::vector<HubPage> search_hub(const std::string& words);    // GGUF models, the most loaded first. Nothing but the words goes out

struct Progress { enum Step { Loading, Waiting, Checking, Broken, Converting, Changed } step; uint64_t done, all; double rate; };  // Waiting: for the connection; Broken: a file was damaged and is loaded again; Changed: another one has taken its place, and all begins anew
using Tell = std::function<void(const Progress&)>;  // called about twice a second; may throw, which stops the work and leaves what can be continued

uint64_t room(const std::string& folder);  // free on that disk; 0 if the system cannot tell
extern uint64_t kRoom;                     // instead of that, in the program for tests
extern double kWaits;                      // 1; there it makes all that is waited for a lost connection shorter
uint64_t loaded_before(const Source& s, const std::string& folder);  // bytes an earlier attempt has left
struct NoSpace : Stopped { using Stopped::Stopped; };
std::string cannot_read(const std::string& type);
std::string why_not(const std::exception& e);  // for the page: what stopped a download. What only a programmer understands goes to the window
struct Offline : Stopped { using Stopped::Stopped; };  // no connection for some minutes
uint64_t space_needed(const Source& s, const std::string& folder);   // free space it takes from here to the converted model. Where that is not known yet it is the least that it can be, and fetch() throws NoSpace once it has seen the beginning of the files, before it loads more
// Returns the model. It is made while its files arrive, so there is never more on the disk than the model and a little of them. Goes on
// with what an earlier attempt has left. If the server sends only whole files, they are loaded and then converted.
std::string fetch(const Source& s, const std::string& folder, const Tell& tell, uint64_t piece = 32 << 20);  // piece: what is loaded at a time; up to five of them are in RAM
void fetch_guess(const Source& s, const std::string& folder, const Tell& tell);  // if it has one and it is not there yet
void fetch_eyes(const std::string& folder, const Tell& tell);   // those of kQwen4, as vision.gguf. Goes on with vision.gguf.part
std::vector<std::string> download(const Source& s, const std::string& folder, const Tell& tell);  // returns the files, all of them checked
// Returns the model, which is written next to the files. ours: those that are not needed any more are removed.
std::string convert(const std::vector<std::string>& files, bool ours, const Tell& tell);

// A file on the web of which parts are read. What fails is tried again for some minutes.
struct WebFile {
    std::string url; uint64_t size = 0; std::string mark;  // size and mark (what the server calls this state of the file) are learnt from the first answer unless they are given
    std::string beside = "";                                // a path: what is there already, from the beginning on, is not loaded
    std::string store = "", store_tag = "";                // where the hub has sent us on to, so that it is not asked for every range
    // way: a file for what arrives. tell: bytes so far, and whether the connection is lost at the moment; may throw
    void read(void* dst, uint64_t n, uint64_t off, const std::string& way, const std::function<void(uint64_t, bool)>& tell = {});
};
struct WebChanged : Stopped { WebChanged(); };  // the file on the server is not the one that `mark` or `size` say
struct WebWhole : Stopped { WebWhole(); };      // this server sends only whole files
struct WebRange { size_t file; uint64_t from, n; };
// Reads ranges over three connections and hands them over in their order; up to four are in RAM at once, and 32MB is a good size for one. tell as in fetch(), the bytes being those since the call
void read_ranges(std::vector<WebFile>& files, const std::vector<WebRange>& ranges, const std::string& way, const std::function<void(const WebRange&, const std::vector<uint8_t>&)>& use, const std::function<void(Progress::Step, uint64_t, double)>& tell);

std::vector<std::string> pieces(const std::string& path);   // all files of the same model: x-00001-of-00003.gguf and so on
std::string in_folder(const std::string& folder, const Remote& f);  // where a file of the hub is put
std::string url_of(const Source& s, const Remote& f);
std::string packed_name(const std::string& path);           // of the model made from it
bool takes_large_files(const std::string& folder);          // more than 4GB, which FAT32 does not
uint64_t size_of(const std::string& path);                  // 0 if there is no such file

}  // namespace mk
