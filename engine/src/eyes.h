// The file with which the standard model sees pictures (vision.h), for whoever has the model without it: fetched when the person asks for it on
// the page, put beside the model as vision.gguf, and used after the program has started itself again (update.h).
#pragma once
#include <optional>
#include <string>

#include "json.h"

namespace mk::eyes {

void opened(const std::string& model, bool missing, const std::string& why);  // missing: the model could see, but there is no such file. why: it is there and cannot be used
// {step, size, done, why}; nothing if there is nothing to say. step: offered, loading, checking (done: 0 to 1), waiting (starts again after the
// answer), later (from the next start on) or unfit, for which why tells the reason. With offered it is what went wrong the last time.
std::optional<Json> state();
void change(const Json& wish);  // {load: true or false}. What has arrived when it is stopped stays, and the next time goes on from there

}  // namespace mk::eyes
