// Reading pictures: turns the pixels of one into vectors that a model reads in place of tokens.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "threadpool.h"

namespace mk {

// What the model gets to see: one vector for every token of the picture, row by row.
struct Sight {
    int cols = 0, rows = 0, dim = 0;
    std::vector<float> v;  // rows * cols * dim
    int tokens() const { return rows * cols; }
};

class Vision {
public:
    using Watch = std::function<bool(double)>;  // told several times a second how much is done, 0 to 1; true: stop, which throws
    virtual ~Vision() = default;
    // The size at which a picture of width x height is read: same shape, sides that the model can divide, neither tiny nor beyond
    // the limit. The browser scales to it, which it does better and faster than we would.
    struct Size { int width = 0, height = 0, tokens = 0; };
    virtual Size fit(int width, int height) const = 0;
    virtual int dim() const = 0;  // length of its vectors
    // rgb: 3 bytes a pixel, rows from the top without gaps. A picture that does not have the size of fit() is scaled first.
    // The encoder's weights are only in memory during the call. They and all it computes with lie in `work`, of needs() bytes, in
    // steps of 64; without one it takes that memory itself. Only the result and small things come on top.
    virtual void use(class Gpu* card) = 0;  // from now on, null: without. What the card cannot take is computed here as before
    virtual uint64_t needs(int width, int height) const = 0;
    virtual Sight encode(const uint8_t* rgb, int width, int height, uint8_t* work = nullptr, const Watch& watch = {}) = 0;
};
std::unique_ptr<Vision> open_vision(const std::string& file, ThreadPool& pool);  // reads the description only; throws if the kind is unknown

}  // namespace mk
