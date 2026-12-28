// Words for a search that say more than anybody has said: 「鬼滅のカナヲってどんな子？」 went out as 「我妻善逸の妹・カナヲ」.
#pragma once
#include <string>
#include <vector>

namespace mk {

// If the model has made up whose sister or son the one of the question is, that person goes out of the goal and the queries, with what was
// borrowed from the name: 我妻善逸の妹・カナヲ（我妻カナヲ）. Without such a person nothing is touched: 帯状疱疹ワクチン and 竈門炭治郎 are right.
// said: what the user wrote; read: what was found so far. Whatever stands there stays. A query that is then about nobody of the question goes.
void only_said(std::string& goal, std::vector<std::string>& queries, const std::string& question, const std::string& said, const std::string& read);

}  // namespace mk
