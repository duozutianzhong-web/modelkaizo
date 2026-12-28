// Words for a search that say more than anybody has said: 「鬼滅のカナヲってどんな子？」 went out as 「我妻善逸の妹・カナヲ」.
#pragma once
#include <string>
#include <vector>

namespace mk {

// Takes out of the goal and the queries what a model has made up about a name of the question: whose sister it is, and a surname before it.
// said: what the user wrote; read: what was found so far. Whatever stands there stays. A query without the name goes, if another is left or the goal.
void only_said(std::string& goal, std::vector<std::string>& queries, const std::string& question, const std::string& said, const std::string& read);

}  // namespace mk
