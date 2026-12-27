#include "vault.h"

#include <stdexcept>

namespace mk {
namespace {
[[noreturn]] void not_yet() { throw std::runtime_error("Changing notes is not possible yet."); }
}  // namespace
struct Vault_edit::Step { std::string path, to, was, now; };
struct Vault_edit::Plan { Change c; std::string vault; std::vector<Step> steps; };

Json Change::json() const {
    Json j = Json::object({{"id", id}, {"file", file}, {"to", to}, {"what", what}, {"before", before}, {"after", after}, {"applied", applied}, {"asked", asked}, {"time", time}, {"chat", chat}});
    for (auto& [name, l] : {std::pair{"also", &also}, std::pair{"online", &online}}) if (!l->empty()) { Json a = Json::array(); for (auto& x : *l) a.a.push_back(x); j.set(name, a); }
    return j;
}
Vault_edit::Vault_edit(Notes& notes, const std::string& home, const Secret& owner) : notes_(notes), dir_(home + "/.notes-undo"), key_(owner, ".notes-undo") {}
Vault_edit::~Vault_edit() = default;
Change Vault_edit::create(const std::string&, const std::string&) { not_yet(); }
Change Vault_edit::append(const std::string&, const std::string&, const std::string&) { not_yet(); }
Change Vault_edit::replace(const std::string&, const std::string&, const std::string&) { not_yet(); }
Change Vault_edit::task(const std::string&, const std::string&, bool) { not_yet(); }
Change Vault_edit::property(const std::string&, const std::string&, const std::string&) { not_yet(); }
Change Vault_edit::move(const std::string&, const std::string&) { not_yet(); }
Change Vault_edit::trash(const std::string&) { not_yet(); }
Json Vault_edit::apply(const std::string&, bool, const std::string&) { not_yet(); }
Json Vault_edit::undo(const std::string&) { not_yet(); }
std::vector<Change> Vault_edit::done(int) { return {}; }
bool Vault_edit::own(const std::string&) { return false; }
Json Vault_edit::list(const std::string&, const std::string&, const std::string&, const std::string&, bool) { not_yet(); }
std::string Vault_edit::daily(int) { not_yet(); }
std::string Vault_edit::open_now() { return ""; }

}  // namespace mk
